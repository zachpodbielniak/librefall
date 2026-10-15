/*
 * lf-character-document.c - the character a character creation builds
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0): the reference-counted record (new, ref, unref,
 * deep copy, setters) is real; validation and building the player are
 * stubs that U4.2 (m4-chargen) replaces, porting Daggerfall Unity's
 * CharacterDocument and StartGameBehaviour (MIT).
 */

#include "librefall.h"

G_DEFINE_BOXED_TYPE(LfCharacterDocument, lf_character_document,
                    lf_character_document_ref, lf_character_document_unref)

/*
 * lf_character_document_new:
 * Everything zero except the fields whose "empty" value is not 0.
 */
LfCharacterDocument *
lf_character_document_new(void)
{
	LfCharacterDocument *self;

	self = g_new0(LfCharacterDocument, 1);
	self->ref_count = 1;
	self->race = LF_RACE_NONE;
	self->gender = LF_MOBILE_GENDER_MALE;
	self->class_index = LF_CHARACTER_DOCUMENT_NO_CLASS;
	self->reflexes = LF_REFLEXES_AVERAGE;
	return self;
}

LfCharacterDocument *
lf_character_document_ref(LfCharacterDocument *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(self->ref_count > 0, NULL);

	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_character_document_unref(LfCharacterDocument *self)
{
	if (self == NULL)
		return;
	g_return_if_fail(self->ref_count > 0);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_clear_pointer(&self->career, lf_career_unref);
	g_free(self->name);
	g_strfreev(self->biography_effects);
	g_strfreev(self->backstory);
	g_free(self);
}

/*
 * lf_character_document_copy:
 * A plain struct copy first, then every owned pointer replaced by its
 * own copy, so the two records share nothing.
 */
LfCharacterDocument *
lf_character_document_copy(const LfCharacterDocument *self)
{
	LfCharacterDocument *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = (LfCharacterDocument *)g_memdup2(self, sizeof(LfCharacterDocument));
	copy->ref_count = 1;
	copy->career = self->career != NULL ? lf_career_copy(self->career) : NULL;
	copy->name = g_strdup(self->name);
	copy->biography_effects = g_strdupv(self->biography_effects);
	copy->backstory = g_strdupv(self->backstory);
	return copy;
}

void
lf_character_document_set_career(
	LfCharacterDocument *self,
	LfCareer            *career,
	gint                 class_index,
	gboolean             is_custom
){
	LfCareer *old;

	g_return_if_fail(self != NULL);

	old = self->career;
	self->career = career != NULL ? lf_career_ref(career) : NULL;
	if (old != NULL)
		lf_career_unref(old);
	self->class_index = class_index;
	self->is_custom = is_custom;
}

void
lf_character_document_set_name(
	LfCharacterDocument *self,
	const gchar         *name
){
	g_return_if_fail(self != NULL);

	g_free(self->name);
	self->name = g_strdup(name);
}

void
lf_character_document_set_biography(
	LfCharacterDocument *self,
	const gchar * const *effects,
	const gchar * const *backstory
){
	gchar **old_effects;
	gchar **old_backstory;

	g_return_if_fail(self != NULL);

	/* copy first: the arguments may point into the record itself */
	old_effects = self->biography_effects;
	old_backstory = self->backstory;
	self->biography_effects = g_strdupv((gchar **)effects);
	self->backstory = g_strdupv((gchar **)backstory);
	g_strfreev(old_effects);
	g_strfreev(old_backstory);
}

/*
 * lf_character_document_validate:
 * M4 contract stub: U4.2 implements it.
 */
gboolean
lf_character_document_validate(
	const LfCharacterDocument  *self,
	GError                    **error
){
	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_character_document_validate: M4 contract stub (U4.2)");
	return FALSE;
}

/*
 * lf_character_document_create_player:
 * M4 contract stub: U4.2 implements it.
 */
LfPlayer *
lf_character_document_create_player(
	const LfCharacterDocument  *self,
	LfSession                  *session,
	GError                    **error
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_character_document_create_player: M4 contract stub (U4.2)");
	return NULL;
}
