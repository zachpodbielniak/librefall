/*
 * lf-character-document.h - the character a character creation builds
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); the record and its memory management are real,
 * lf_character_document_validate() and
 * lf_character_document_create_player() are implemented by U4.2
 * (m4-chargen).  Daggerfall Unity's CharacterDocument (MIT).  See
 * docs/design/m4-contract.org and docs/ui/chargen.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CHARACTER_DOCUMENT_H
#define LF_CHARACTER_DOCUMENT_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "formats/lf-class-file.h"
#include "mastery/lf-mastery-rules.h"

G_BEGIN_DECLS

/**
 * LF_CHARACTER_DOCUMENT_NO_CLASS:
 *
 * #LfCharacterDocument.class_index before a class was chosen.
 */
#define LF_CHARACTER_DOCUMENT_NO_CLASS (-1)

/**
 * LfCharacterDocument:
 * @race: the race (%LF_RACE_NONE until chosen)
 * @gender: %LF_MOBILE_GENDER_MALE or %LF_MOBILE_GENDER_FEMALE
 * @career: (nullable): the class; owned (a reference) and replaced with
 *   lf_character_document_set_career()
 * @class_index: the classic class number 0 .. 17 the class came from;
 *   for a custom class the most similar classic class (the biography
 *   questionnaire BIOG<class_index>T0.TXT follows it);
 *   %LF_CHARACTER_DOCUMENT_NO_CLASS before a choice
 * @is_custom: the class was built in the custom class window
 * @name: (nullable): the character's name; owned, set with
 *   lf_character_document_set_name()
 * @face_index: the face, 0 .. 9
 * @starting_attributes: rolled attributes before bonus points
 * @working_attributes: attributes with the bonus points spent
 * @bonus_attribute_points: attribute bonus points not yet spent
 * @starting_skills: skills before bonus points (by #LfSkill)
 * @working_skills: skills with the bonus points spent
 * @reflexes: the chosen reflexes
 * @max_health: rolled maximum health (0 until rolled)
 * @reputation: starting reputation per #LfSocialGroup (custom class
 *   reputation choices and biography answers)
 * @biography_index: the BIOG questionnaire variant (the T digit)
 * @biography_effects: (array zero-terminated=1) (nullable): the raw
 *   effect lines of the biography answers (BIOG syntax, e.g. "GP + 100");
 *   owned, set with lf_character_document_set_biography()
 * @backstory: (array zero-terminated=1) (nullable): the backstory text
 *   lines; owned, set with lf_character_document_set_biography()
 * @leveling: the leveling mode the character chose (M11; classic by
 *   default, lf_chargen_set_path())
 * @specialisation: the arcane specialisation chosen (M11; none)
 *
 * What character creation produced: everything a new game needs to
 * build the player entity.  A reference-counted boxed record: the
 * chargen flow (#LfChargen) owns one and hands it out with
 * #LfChargen::finished; copies are deep.
 *
 * Text fields hold the player's own input or data from the user's
 * ARENA2 files at run time; nothing here is shipped game text.
 */
struct _LfCharacterDocument {
	LfRace          race;
	LfMobileGender  gender;
	LfCareer       *career;
	gint            class_index;
	gboolean        is_custom;
	gchar          *name;
	gint            face_index;
	gint            starting_attributes[8];
	gint            working_attributes[8];
	gint            bonus_attribute_points;
	gint            starting_skills[35];
	gint            working_skills[35];
	LfReflexes      reflexes;
	gint            max_health;
	gint            reputation[5];
	gint            biography_index;
	gchar         **biography_effects;
	gchar         **backstory;
	LfLevelingMode    leveling;
	LfSpecialisation  specialisation;

	/*< private >*/
	gint            ref_count;
};

GType lf_character_document_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CHARACTER_DOCUMENT (lf_character_document_get_type())

/**
 * lf_character_document_new:
 *
 * An empty character: race none, male, no class, no name, face 0,
 * every attribute and skill 0, average reflexes, no reputation, no
 * biography.
 *
 * Returns: (transfer full): a new #LfCharacterDocument
 */
LfCharacterDocument *
lf_character_document_new(void);

/**
 * lf_character_document_ref:
 * @self: an #LfCharacterDocument
 *
 * Returns: (transfer full): @self
 */
LfCharacterDocument *
lf_character_document_ref(LfCharacterDocument *self);

/**
 * lf_character_document_unref:
 * @self: (nullable): an #LfCharacterDocument
 *
 * Drops a reference; the last frees the record, its career reference
 * and its strings.
 */
void
lf_character_document_unref(LfCharacterDocument *self);

/**
 * lf_character_document_copy:
 * @self: an #LfCharacterDocument
 *
 * Returns: (transfer full): a deep copy (the career is copied too, so
 *   editing a custom class in the copy leaves @self alone)
 */
LfCharacterDocument *
lf_character_document_copy(const LfCharacterDocument *self);

/**
 * lf_character_document_set_career:
 * @self: an #LfCharacterDocument
 * @career: (nullable): the class (a reference is taken)
 * @class_index: the classic class number, or
 *   %LF_CHARACTER_DOCUMENT_NO_CLASS
 * @is_custom: whether the class is a custom class
 */
void
lf_character_document_set_career(
	LfCharacterDocument *self,
	LfCareer            *career,
	gint                 class_index,
	gboolean             is_custom
);

/**
 * lf_character_document_set_name:
 * @self: an #LfCharacterDocument
 * @name: (nullable): the name (copied)
 */
void
lf_character_document_set_name(
	LfCharacterDocument *self,
	const gchar         *name
);

/**
 * lf_character_document_set_biography:
 * @self: an #LfCharacterDocument
 * @effects: (array zero-terminated=1) (nullable): raw effect lines
 *   (copied)
 * @backstory: (array zero-terminated=1) (nullable): backstory lines
 *   (copied)
 */
void
lf_character_document_set_biography(
	LfCharacterDocument *self,
	const gchar * const *effects,
	const gchar * const *backstory
);

/**
 * lf_character_document_validate:
 * @self: an #LfCharacterDocument
 * @error: return location for a #GError
 *
 * Checks the record is a finished character: a race, a gender, a
 * class, a non-empty name of printable characters, the face in range,
 * every attribute and skill in its classic range, no bonus attribute
 * points left.  (U4.2)
 *
 * Returns: %TRUE when complete; %FALSE with %LF_ERROR_INVALID_DATA
 *   naming the first problem
 */
gboolean
lf_character_document_validate(
	const LfCharacterDocument  *self,
	GError                    **error
);

/**
 * lf_character_document_create_player:
 * @self: a finished #LfCharacterDocument
 * @session: the session the player will live in (item templates,
 *   random source, tables)
 * @error: return location for a #GError
 *
 * Builds the player entity of a new game the way Daggerfall Unity's
 * StartGameBehaviour.SetCharacterSheet and AssignStartingEquipment do:
 * name, gender, race, face, reflexes, career, the working attributes
 * and skills, level 1 with the rolled maximum health, fatigue and
 * magicka from the attributes, the starting level-up skill sum, the
 * the biography effects (skills, gold, items, reputation and the lasting
 * #LfBiographyModifier values; DFU BiogFile.ApplyPlayerEffect; a line it
 * cannot apply is logged and skipped, faction reputation waits for the
 * factions of M6), then the class's starting gear (worn clothes, a
 * spellbook, the class weapon in the pack; torches with
 * `enhancements.player-torch-from-items`) and 100 gold, and the starting
 * level-up skill sum.  Starting spells arrive with M5.  (U4.2)
 *
 * Returns: (transfer full) (nullable): the player, or %NULL with
 *   %LF_ERROR_INVALID_DATA for an unfinished record
 */
LfPlayer *
lf_character_document_create_player(
	const LfCharacterDocument  *self,
	LfSession                  *session,
	GError                    **error
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfCharacterDocument, lf_character_document_unref)

G_END_DECLS

#endif /* LF_CHARACTER_DOCUMENT_H */
