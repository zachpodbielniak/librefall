/*
 * lf-chargen.c - the character creation flow
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0): the object, its signals, the document and the
 * step getter are real; every step function is a stub ("M4 contract
 * stub: U4.2 implements it") that fails with LF_ERROR_NOT_IMPLEMENTED.
 * U4.2 (m4-chargen) ports Daggerfall Unity's StartNewGameWizard and the
 * CreateChar* windows' rules (MIT).
 */

#include "librefall.h"

enum {
	SIGNAL_STEP_CHANGED,
	SIGNAL_MESSAGE,
	SIGNAL_FINISHED,
	SIGNAL_CANCELLED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfChargen {
	GObject               parent_instance;

	GWeakRef              session;
	LfChargenStep         step;
	LfCharacterDocument  *document;
	guint                 class_question;
	guint                 biography_question;
};

G_DEFINE_FINAL_TYPE(LfChargen, lf_chargen, G_TYPE_OBJECT)

/* the error every M4 contract stub of this file reports */
static void
stub_error(
	GError      **error,
	const gchar  *function
){
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED, "%s: M4 contract stub (U4.2)",
	            function);
}

static void
lf_chargen_finalize(GObject *object)
{
	LfChargen *self;

	self = LF_CHARGEN(object);
	g_weak_ref_clear(&self->session);
	g_clear_pointer(&self->document, lf_character_document_unref);

	G_OBJECT_CLASS(lf_chargen_parent_class)->finalize(object);
}

static void
lf_chargen_class_init(LfChargenClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->finalize = lf_chargen_finalize;

	/* documented in lf-chargen.h */
	signals[SIGNAL_STEP_CHANGED] = g_signal_new("step-changed",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, LF_TYPE_CHARGEN_STEP);
	signals[SIGNAL_MESSAGE] = g_signal_new("message",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, G_TYPE_STRING);
	signals[SIGNAL_FINISHED] = g_signal_new("finished",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, LF_TYPE_CHARACTER_DOCUMENT);
	signals[SIGNAL_CANCELLED] = g_signal_new("cancelled",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 0);
}

static void
lf_chargen_init(LfChargen *self)
{
	g_weak_ref_init(&self->session, NULL);
	self->step = LF_CHARGEN_STEP_RACE;
	self->document = lf_character_document_new();
}

/* the session is held weakly: the front end owns both */
LfChargen *
lf_chargen_new(LfSession *session)
{
	LfChargen *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfChargen *)g_object_new(LF_TYPE_CHARGEN, NULL);
	g_weak_ref_set(&self->session, session);
	return self;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_load_data(
	LfChargen  *self,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	stub_error(error, "lf_chargen_load_data");
	return FALSE;
}

LfChargenStep
lf_chargen_get_step(LfChargen *self)
{
	g_return_val_if_fail(LF_IS_CHARGEN(self), LF_CHARGEN_STEP_RACE);

	return self->step;
}

LfCharacterDocument *
lf_chargen_get_document(LfChargen *self)
{
	g_return_val_if_fail(LF_IS_CHARGEN(self), NULL);

	return self->document;
}

/*
 * lf_chargen_get_session:
 * The weak reference is resolved and the strong reference dropped at
 * once: callers run on the session's thread while the front end keeps
 * the session alive, so the borrowed pointer stays valid for the call.
 */
LfSession *
lf_chargen_get_session(LfChargen *self)
{
	LfSession *session;

	g_return_val_if_fail(LF_IS_CHARGEN(self), NULL);

	session = (LfSession *)g_weak_ref_get(&self->session);
	if (session != NULL)
		g_object_unref(session);
	return session;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_select_race(
	LfChargen  *self,
	LfRace      race,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)race;
	stub_error(error, "lf_chargen_select_race");
	return FALSE;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_select_gender(
	LfChargen       *self,
	LfMobileGender   gender,
	GError         **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)gender;
	stub_error(error, "lf_chargen_select_gender");
	return FALSE;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_choose_class_method(
	LfChargen  *self,
	gboolean    generate,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)generate;
	stub_error(error, "lf_chargen_choose_class_method");
	return FALSE;
}

guint
lf_chargen_get_class_question(LfChargen *self)
{
	g_return_val_if_fail(LF_IS_CHARGEN(self), 0);

	return self->class_question;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_answer_class_question(
	LfChargen  *self,
	guint       answer,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)answer;
	stub_error(error, "lf_chargen_answer_class_question");
	return FALSE;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_select_class(
	LfChargen  *self,
	gint        class_index,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)class_index;
	stub_error(error, "lf_chargen_select_class");
	return FALSE;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_set_custom_class(
	LfChargen   *self,
	LfCareer    *career,
	const gint  *reputation,
	GError     **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(career != NULL, FALSE);
	g_return_val_if_fail(reputation != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	stub_error(error, "lf_chargen_set_custom_class");
	return FALSE;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_choose_biography_method(
	LfChargen  *self,
	gboolean    answer_questions,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)answer_questions;
	stub_error(error, "lf_chargen_choose_biography_method");
	return FALSE;
}

guint
lf_chargen_get_biography_question(LfChargen *self)
{
	g_return_val_if_fail(LF_IS_CHARGEN(self), 0);

	return self->biography_question;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_answer_biography_question(
	LfChargen  *self,
	guint       answer,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)answer;
	stub_error(error, "lf_chargen_answer_biography_question");
	return FALSE;
}

/* M4 contract stub: U4.2 implements it */
gchar *
lf_chargen_random_name(LfChargen *self)
{
	g_return_val_if_fail(LF_IS_CHARGEN(self), NULL);

	return NULL;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_set_name(
	LfChargen    *self,
	const gchar  *name,
	GError      **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	stub_error(error, "lf_chargen_set_name");
	return FALSE;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_set_face(
	LfChargen  *self,
	gint        face_index,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)face_index;
	stub_error(error, "lf_chargen_set_face");
	return FALSE;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_reroll_attributes(
	LfChargen  *self,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	stub_error(error, "lf_chargen_reroll_attributes");
	return FALSE;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_add_attribute_points(
	LfChargen    *self,
	LfAttribute   attribute,
	gint          points,
	GError      **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)attribute;
	(void)points;
	stub_error(error, "lf_chargen_add_attribute_points");
	return FALSE;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_add_skill_points(
	LfChargen  *self,
	LfSkill     skill,
	gint        points,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)skill;
	(void)points;
	stub_error(error, "lf_chargen_add_skill_points");
	return FALSE;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_select_reflexes(
	LfChargen   *self,
	LfReflexes   reflexes,
	GError     **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)reflexes;
	stub_error(error, "lf_chargen_select_reflexes");
	return FALSE;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_next(
	LfChargen  *self,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	stub_error(error, "lf_chargen_next");
	return FALSE;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_accept(
	LfChargen  *self,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	stub_error(error, "lf_chargen_accept");
	return FALSE;
}

/* M4 contract stub: U4.2 implements it */
gboolean
lf_chargen_back(LfChargen *self)
{
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);

	return FALSE;
}

/* M4 contract stub: U4.2 implements it */
LfCharacterDocument *
lf_chargen_roll_random(
	LfChargen  *self,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	stub_error(error, "lf_chargen_roll_random");
	return NULL;
}
