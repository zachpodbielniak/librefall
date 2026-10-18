/*
 * lf-chargen.c - the character creation flow
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The step machine of character creation, GPU-free: a port of the rules
 * of Daggerfall Unity's StartNewGameWizard (step order and the cancel
 * branches), CreateCharClassQuestions (ten random questions, the path
 * tallies, CLASSES.DAT), CreateCharClassSelect, CreateCharChooseBio and
 * CreateCharBiography (random or chosen answers, the reputation note,
 * the backstory), CreateCharNameSelect (NAMEGEN names), StatsRollout
 * (attribute rolls and the bonus pool), SkillsRollout (skill rolls and
 * the three bonus pools), CreateCharReflexSelect and CreateCharSummary
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop).  Random
 * decisions draw from the session's LfRandom, never from the clock.
 * The custom class rules live in lf-chargen-custom.c, the data side in
 * lf-chargen-data.c.  See docs/ui/chargen.org and docs/licenses.org.
 */

#include "librefall.h"
#include "ui/windows/chargen/lf-chargen-private.h"

#include <string.h>

enum {
	SIGNAL_STEP_CHANGED,
	SIGNAL_MESSAGE,
	SIGNAL_FINISHED,
	SIGNAL_CANCELLED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfChargen, lf_chargen, G_TYPE_OBJECT)

static void
lf_chargen_finalize(GObject *object)
{
	LfChargen *self;
	guint i;

	self = LF_CHARGEN(object);
	g_weak_ref_clear(&self->session);
	g_clear_pointer(&self->document, lf_character_document_unref);
	g_clear_pointer(&self->classes, g_ptr_array_unref);
	g_clear_object(&self->classes_dat);
	g_free(self->answer_source);
	g_clear_object(&self->text);
	g_clear_object(&self->namegen);
	g_clear_object(&self->names);
	for (i = 0; i <= LF_RACE_COUNT; i++)
		g_clear_pointer(&self->races[i], lf_race_template_unref);
	g_clear_object(&self->own_random);
	g_clear_object(&self->biog);
	g_clear_pointer(&self->effects, g_ptr_array_unref);
	g_clear_pointer(&self->rolled_for, lf_career_unref);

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
	self->suggested_class = -1;
	self->skills_need_roll = TRUE;
}

/* the session's configuration, NULL without a session */
static LfConfig *
config_of(LfChargen *self)
{
	g_autoptr(LfSession) session = NULL;

	session = (LfSession *)g_weak_ref_get(&self->session);
	return session != NULL ? lf_session_get_config(session) : NULL;
}

static gboolean
option_on(
	LfChargen   *self,
	const gchar *name
){
	LfConfig *config;
	gboolean value;

	config = config_of(self);
	value = FALSE;
	if (config != NULL)
		g_object_get(config, name, &value, NULL);
	return value;
}

/* M11 (U11.4): a new document's path is progression.leveling's, no school */
static void
default_path(LfChargen *self)
{
	LfConfig *config;
	LfLevelingMode mode;

	config = config_of(self);
	mode = LF_LEVELING_MODE_CLASSIC;
	if (config != NULL)
		g_object_get(config, "progression-leveling", &mode, NULL);
	self->document->leveling = mode;
	self->document->specialisation = LF_SPECIALISATION_NONE;
}

/* the session is held weakly: the front end owns both */
LfChargen *
lf_chargen_new(LfSession *session)
{
	LfChargen *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfChargen *)g_object_new(LF_TYPE_CHARGEN, NULL);
	g_weak_ref_set(&self->session, session);
	default_path(self);
	return self;
}

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */

LfRandom *
lf_chargen_get_random(LfChargen *self)
{
	g_autoptr(LfSession) session = NULL;
	LfRandom *random;

	session = (LfSession *)g_weak_ref_get(&self->session);
	random = session != NULL ? lf_session_get_random(session) : NULL;
	if (random != NULL)
		return random;
	/* a bare session has none: a fixed seed keeps creation deterministic */
	if (self->own_random == NULL)
		self->own_random = lf_random_new(0);
	return self->own_random;
}

void
lf_chargen_emit_message(
	LfChargen   *self,
	const gchar *text
){
	if (text != NULL && text[0] != '\0')
		g_signal_emit(self, signals[SIGNAL_MESSAGE], 0, text);
}

/* the message of a TEXT.RSC record, or @fallback without it */
static void
emit_record(
	LfChargen   *self,
	gint         record,
	const gchar *fallback
){
	g_autofree gchar *text = NULL;

	text = lf_chargen_data_record_text(self, record);
	lf_chargen_emit_message(self, text != NULL ? text : fallback);
}

static void
set_step(
	LfChargen     *self,
	LfChargenStep  step
){
	if (self->step == step)
		return;
	self->step = step;
	g_signal_emit(self, signals[SIGNAL_STEP_CHANGED], 0, step);
}

/* the wrong-step error every step function reports */
static gboolean
require_step(
	LfChargen      *self,
	const gchar    *function,
	LfChargenStep   step,
	LfChargenStep   other,
	GError        **error
){
	if (self->step == step || self->step == other)
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: character creation is at step '%s'",
	            function, lf_enum_to_nick(LF_TYPE_CHARGEN_STEP, (gint)self->step));
	return FALSE;
}

/* the career of a classic class number, NULL when the file is missing */
static LfCareer *
classic_career(
	LfChargen *self,
	gint       class_index
){
	if (self->classes == NULL || class_index < 0 || class_index >= LF_CHARGEN_CLASSIC_CLASSES ||
	    (guint)class_index >= self->classes->len)
		return NULL;
	return (LfCareer *)g_ptr_array_index(self->classes, class_index);
}

/* whether @name is a name the classic name field takes */
static gboolean
valid_name(const gchar *name)
{
	const gchar *p;
	glong length;

	if (name == NULL || !g_utf8_validate(name, -1, NULL))
		return FALSE;
	length = g_utf8_strlen(name, -1);
	if (length < 1 || length > LF_CHARGEN_MAX_NAME_LENGTH)
		return FALSE;
	for (p = name; *p != '\0'; p = g_utf8_next_char(p)) {
		if (!g_unichar_isprint(g_utf8_get_char(p)))
			return FALSE;
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* data                                                                */
/* ------------------------------------------------------------------ */

/* CLASSES.DAT: missing or malformed only disables the questionnaire */
static void
load_classes_dat(
	LfChargen *self,
	LfVfs     *vfs,
	LfTables  *tables
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) local = NULL;

	bytes = lf_vfs_map_arena2(vfs, "CLASSES.DAT", &local);
	if (bytes == NULL) {
		g_debug("chargen: no CLASSES.DAT, no class questionnaire: %s", local->message);
		return;
	}
	self->classes_dat = lf_classes_dat_new_from_bytes(bytes, &local);
	if (self->classes_dat == NULL) {
		g_message("chargen: CLASSES.DAT is unreadable, no class questionnaire: %s",
		          local->message);
		return;
	}
	if (!lf_chargen_data_load_answer_table(vfs, tables, self->answer_table, &self->answer_source,
	                                       &local)) {
		g_message("chargen: no class questionnaire answer table: %s", local->message);
		g_clear_object(&self->classes_dat);
	}
}

/* TEXT.RSC and NAMEGEN.DAT are optional */
static void
load_optional(
	LfChargen *self,
	LfVfs     *vfs
){
	g_autoptr(GBytes) text = NULL;
	g_autoptr(GBytes) namegen = NULL;
	g_autoptr(GError) local = NULL;

	text = lf_vfs_map_arena2(vfs, "TEXT.RSC", NULL);
	if (text != NULL) {
		self->text = lf_text_rsc_new_from_bytes(text, &local);
		if (self->text == NULL) {
			g_message("chargen: TEXT.RSC is unreadable: %s", local->message);
			g_clear_error(&local);
		}
	}
	namegen = lf_vfs_map_arena2(vfs, "NAMEGEN.DAT", NULL);
	if (namegen != NULL) {
		self->namegen = lf_namegen_file_new_from_bytes(namegen, &local);
		{
			LfNamegenFile *localized;

			/* M9: a translation pack's name banks over NAMEGEN.DAT */
			localized = lf_l10n_localize_namegen(lf_l10n_get_default(), self->namegen);
			g_clear_object(&self->namegen);
			self->namegen = localized;
		}
		if (self->namegen != NULL)
			self->names = lf_name_generator_new(self->namegen);
		else
			g_message("chargen: NAMEGEN.DAT is unreadable, no random names: %s",
			          local->message);
	}
}

/*
 * lf_chargen_load_data:
 * Classes (the session's, else read now) and the race table are
 * required; everything else degrades.  Nothing is kept on failure, so a
 * later call tries again.
 */
gboolean
lf_chargen_load_data(
	LfChargen  *self,
	GError    **error
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) classes = NULL;
	LfRaceTemplate *races[LF_RACE_COUNT + 1];
	LfTables *tables;
	LfVfs *vfs;
	gboolean any;
	guint i;
	gint r;

	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->loaded)
		return TRUE;
	session = (LfSession *)g_weak_ref_get(&self->session);
	if (session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "character creation: the session is gone");
		return FALSE;
	}
	vfs = lf_session_get_vfs(session);
	if (vfs == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "character creation needs the game data (no ARENA2)");
		return FALSE;
	}
	tables = lf_session_get_tables(session);
	if (tables == NULL)
		tables = lf_tables_get_default();

	/* --- the classes: CLASS00.CFG .. CLASS17.CFG --- */
	if (lf_session_get_classes(session) != NULL)
		classes = g_ptr_array_ref(lf_session_get_classes(session));
	else {
		classes = lf_class_file_load_classes(vfs, error);
		if (classes == NULL)
			return FALSE;
	}
	any = FALSE;
	for (i = 0; i < classes->len && i < LF_CHARGEN_CLASSIC_CLASSES; i++)
		any = any || g_ptr_array_index(classes, i) != NULL;
	if (!any) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "character creation needs the class files CLASS00.CFG .. CLASS17.CFG");
		return FALSE;
	}

	/* --- the races --- */
	memset(races, 0, sizeof(races));
	for (r = LF_RACE_BRETON; r <= LF_RACE_ARGONIAN; r++) {
		races[r] = lf_race_template_lookup(tables, (LfRace)r, error);
		if (races[r] == NULL) {
			for (r = 0; r <= LF_RACE_COUNT; r++)
				g_clear_pointer(&races[r], lf_race_template_unref);
			return FALSE;
		}
	}

	/* --- commit --- */
	self->classes = (GPtrArray *)g_steal_pointer(&classes);
	memcpy(self->races, races, sizeof(races));
	load_classes_dat(self, vfs, tables);
	load_optional(self, vfs);
	self->loaded = TRUE;
	return TRUE;
}

gboolean
lf_chargen_ensure_data(
	LfChargen  *self,
	GError    **error
){
	if (self->loaded)
		return TRUE;
	return lf_chargen_load_data(self, error);
}

/* ------------------------------------------------------------------ */
/* getters                                                             */
/* ------------------------------------------------------------------ */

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

GPtrArray *
lf_chargen_get_classes(LfChargen *self)
{
	g_return_val_if_fail(LF_IS_CHARGEN(self), NULL);

	return self->classes;
}

LfRaceTemplate *
lf_chargen_get_race_template(
	LfChargen *self,
	LfRace     race
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), NULL);

	if (race < LF_RACE_BRETON || race > LF_RACE_ARGONIAN)
		return NULL;
	return self->races[race];
}

/* the TAMRIEL2.IMG colours are the race ids (RaceTemplate.ID) */
LfRace
lf_chargen_race_for_map_index(
	LfChargen *self,
	guint      index
){
	guint r;

	g_return_val_if_fail(LF_IS_CHARGEN(self), LF_RACE_NONE);

	for (r = LF_RACE_BRETON; r <= LF_RACE_ARGONIAN; r++) {
		if (self->races[r] != NULL && (guint)self->races[r]->race == index)
			return (LfRace)r;
	}
	return LF_RACE_NONE;
}

gboolean
lf_chargen_has_class_questions(LfChargen *self)
{
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);

	return self->classes_dat != NULL;
}

gboolean
lf_chargen_has_biography(LfChargen *self)
{
	g_autoptr(GArray) variants = NULL;

	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);

	variants = lf_chargen_data_biography_variants(self, self->document->class_index);
	return variants->len > 0;
}

gboolean
lf_chargen_has_names(LfChargen *self)
{
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);

	return self->names != NULL;
}

guint
lf_chargen_get_class_tally(
	LfChargen *self,
	guint      path
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), 0);

	return path < LF_CHARGEN_PATH_COUNT ? self->tallies[path] : 0;
}

gint
lf_chargen_get_skill_pool(
	LfChargen *self,
	guint      group
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), 0);

	return group < LF_CHARGEN_GROUP_COUNT ? self->skill_pools[group] : 0;
}

gint
lf_chargen_skill_group(
	LfChargen *self,
	LfSkill    skill
){
	LfCareer *career;
	guint i;

	g_return_val_if_fail(LF_IS_CHARGEN(self), -1);

	career = self->document->career;
	if (career == NULL || skill < 0 || skill >= LF_SKILL_COUNT)
		return -1;
	for (i = 0; i < 3; i++) {
		if (career->primary_skills[i] == skill)
			return LF_CHARGEN_GROUP_PRIMARY;
	}
	for (i = 0; i < 3; i++) {
		if (career->major_skills[i] == skill)
			return LF_CHARGEN_GROUP_MAJOR;
	}
	for (i = 0; i < 6; i++) {
		if (career->minor_skills[i] == skill)
			return LF_CHARGEN_GROUP_MINOR;
	}
	return -1;
}

guint
lf_chargen_get_class_question(LfChargen *self)
{
	g_return_val_if_fail(LF_IS_CHARGEN(self), 0);

	return self->class_question;
}

guint
lf_chargen_get_biography_question(LfChargen *self)
{
	g_return_val_if_fail(LF_IS_CHARGEN(self), 0);

	return self->biography_question;
}

/* ------------------------------------------------------------------ */
/* rolls                                                               */
/* ------------------------------------------------------------------ */

/*
 * roll_attributes:
 * StatsRollout.Reroll: each class attribute plus 0 .. 10, a bonus pool
 * of 6 .. 14; FormulaHelper.RollMaxHealth at level 1.
 */
static void
roll_attributes(LfChargen *self)
{
	LfCharacterDocument *doc;
	LfCareer *career;
	LfRandom *random;
	gint value;
	guint i;

	doc = self->document;
	career = doc->career;
	random = lf_chargen_get_random(self);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		value = (career != NULL ? career->attributes[i] : LF_CHARGEN_CUSTOM_ATTRIBUTE_BASE) +
		        lf_random_range_inclusive(random, 0, LF_CHARGEN_ATTRIBUTE_ROLL_MAX);
		value = CLAMP(value, 1, LF_FORMULAS_MAX_STAT_VALUE);
		doc->starting_attributes[i] = value;
		doc->working_attributes[i] = value;
	}
	doc->bonus_attribute_points = lf_random_range_inclusive(random, LF_CHARGEN_BONUS_POOL_MIN,
	                                                        LF_CHARGEN_BONUS_POOL_MAX);
	doc->max_health = lf_formulas_roll_max_health(1,
		doc->working_attributes[LF_ATTRIBUTE_ENDURANCE],
		career != NULL ? career->hit_points_per_level : 0, random);
	g_clear_pointer(&self->rolled_for, lf_career_unref);
	self->rolled_for = career != NULL ? lf_career_ref(career) : NULL;
}

/*
 * roll_skills:
 * SkillsRollout.Reroll: every skill 3 .. 6, primary 28 + 0 .. 3, major
 * 18 + 0 .. 3, minor 13 + 0 .. 3; six bonus points per group.
 */
static void
roll_skills(LfChargen *self)
{
	LfCharacterDocument *doc;
	LfCareer *career;
	LfRandom *random;
	guint i;

	doc = self->document;
	career = doc->career;
	random = lf_chargen_get_random(self);
	for (i = 0; i < LF_SKILL_COUNT; i++)
		doc->starting_skills[i] = lf_random_range_inclusive(random, LF_CHARGEN_OTHER_SKILL_MIN,
		                                                    LF_CHARGEN_OTHER_SKILL_MAX);
	if (career != NULL) {
		for (i = 0; i < 3; i++) {
			if (career->primary_skills[i] >= 0 && career->primary_skills[i] < LF_SKILL_COUNT)
				doc->starting_skills[career->primary_skills[i]] = LF_CHARGEN_PRIMARY_SKILL_MIN +
					lf_random_range_inclusive(random, 0, LF_CHARGEN_SKILL_ROLL_MAX);
		}
		for (i = 0; i < 3; i++) {
			if (career->major_skills[i] >= 0 && career->major_skills[i] < LF_SKILL_COUNT)
				doc->starting_skills[career->major_skills[i]] = LF_CHARGEN_MAJOR_SKILL_MIN +
					lf_random_range_inclusive(random, 0, LF_CHARGEN_SKILL_ROLL_MAX);
		}
		for (i = 0; i < 6; i++) {
			if (career->minor_skills[i] >= 0 && career->minor_skills[i] < LF_SKILL_COUNT)
				doc->starting_skills[career->minor_skills[i]] = LF_CHARGEN_MINOR_SKILL_MIN +
					lf_random_range_inclusive(random, 0, LF_CHARGEN_SKILL_ROLL_MAX);
		}
	}
	memcpy(doc->working_skills, doc->starting_skills, sizeof(doc->working_skills));
	for (i = 0; i < LF_CHARGEN_GROUP_COUNT; i++)
		self->skill_pools[i] = LF_CHARGEN_SKILL_POOL;
	self->skills_need_roll = FALSE;
}

/* ------------------------------------------------------------------ */
/* race, gender, class                                                 */
/* ------------------------------------------------------------------ */

gboolean
lf_chargen_select_race(
	LfChargen  *self,
	LfRace      race,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_chargen_ensure_data(self, error) ||
	    !require_step(self, "select_race", LF_CHARGEN_STEP_RACE, LF_CHARGEN_STEP_RACE, error))
		return FALSE;
	if (lf_chargen_get_race_template(self, race) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "select_race: %d is not a playable race",
		            (gint)race);
		return FALSE;
	}
	self->document->race = race;
	set_step(self, LF_CHARGEN_STEP_GENDER);
	return TRUE;
}

gboolean
lf_chargen_select_gender(
	LfChargen       *self,
	LfMobileGender   gender,
	GError         **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_step(self, "select_gender", LF_CHARGEN_STEP_GENDER, LF_CHARGEN_STEP_GENDER, error))
		return FALSE;
	if (gender != LF_MOBILE_GENDER_MALE && gender != LF_MOBILE_GENDER_FEMALE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "select_gender: a character is male or female");
		return FALSE;
	}
	self->document->gender = gender;
	set_step(self, LF_CHARGEN_STEP_CLASS_METHOD);
	return TRUE;
}

/*
 * pick_questions:
 * GetQuestions: ten distinct questions of the 40, each a random pick
 * that moves to the next free question when taken.
 */
static void
pick_questions(LfChargen *self)
{
	gboolean taken[LF_CHARGEN_QUESTION_POOL];
	LfRandom *random;
	guint index;
	guint i;

	random = lf_chargen_get_random(self);
	memset(taken, 0, sizeof(taken));
	for (i = 0; i < LF_CHARGEN_CLASS_QUESTION_COUNT; i++) {
		index = (guint)lf_random_range(random, 0, LF_CHARGEN_QUESTION_POOL);
		while (taken[index])
			index = (index + 1) % LF_CHARGEN_QUESTION_POOL;
		taken[index] = TRUE;
		self->questions[i] = index;
	}
}

gboolean
lf_chargen_choose_class_method(
	LfChargen  *self,
	gboolean    generate,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_chargen_ensure_data(self, error) ||
	    !require_step(self, "choose_class_method", LF_CHARGEN_STEP_CLASS_METHOD,
	                  LF_CHARGEN_STEP_CLASS_METHOD, error))
		return FALSE;
	if (!generate) {
		set_step(self, LF_CHARGEN_STEP_CLASS_LIST);
		return TRUE;
	}
	if (self->classes_dat == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "the class questionnaire needs CLASSES.DAT and its answer table");
		return FALSE;
	}
	pick_questions(self);
	memset(self->tallies, 0, sizeof(self->tallies));
	self->class_question = 0;
	self->suggested_class = -1;
	set_step(self, LF_CHARGEN_STEP_CLASS_QUESTIONS);
	return TRUE;
}

/* the TEXT.RSC question asked at position @position (0 .. 9) */
guint
lf_chargen_question_index(
	LfChargen *self,
	guint      position
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), 0);

	return position < LF_CHARGEN_CLASS_QUESTION_COUNT ? self->questions[position] : 0;
}

/* a classic class becomes the document's (a reference to the shared career) */
static void
take_classic_class(
	LfChargen *self,
	gint       class_index
){
	memset(self->document->reputation, 0, sizeof(self->document->reputation));
	lf_character_document_set_career(self->document, classic_career(self, class_index),
	                                  class_index, FALSE);
}

/*
 * lf_chargen_answer_class_question:
 * AnswerAndPlayAnim: the answer's path from the table, a tally; after
 * the tenth the class CLASSES.DAT names waits as the suggestion (its
 * description, a yes/no question, as the message: EndQuestions), or the
 * class list follows when none matches.  The message is emitted after
 * the step change so it belongs to the step the player then sees.
 */
gboolean
lf_chargen_answer_class_question(
	LfChargen  *self,
	guint       answer,
	GError    **error
){
	g_autofree gchar *fallback = NULL;
	guint path;
	gint class_index;

	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_step(self, "answer_class_question", LF_CHARGEN_STEP_CLASS_QUESTIONS,
	                  LF_CHARGEN_STEP_CLASS_QUESTIONS, error))
		return FALSE;
	if (self->class_question >= LF_CHARGEN_CLASS_QUESTION_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "answer_class_question: every question is answered; "
		            "accept or refuse the suggested class");
		return FALSE;
	}
	if (answer >= LF_CHARGEN_CLASS_ANSWERS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "answer_class_question: answer %u is not a, b or c", answer);
		return FALSE;
	}
	path = self->answer_table[self->questions[self->class_question] * LF_CHARGEN_CLASS_ANSWERS +
	                          answer];
	self->tallies[path]++;
	self->class_question++;
	if (self->class_question < LF_CHARGEN_CLASS_QUESTION_COUNT)
		return TRUE;

	/* --- the last answer: CLASSES.DAT picks the class --- */
	class_index = lf_classes_dat_find_class(self->classes_dat,
	                                        self->tallies[LF_CHARGEN_PATH_WARRIOR],
	                                        self->tallies[LF_CHARGEN_PATH_ROGUE],
	                                        self->tallies[LF_CHARGEN_PATH_MAGE]);
	if (classic_career(self, class_index) == NULL) {
		self->suggested_class = -1;
		set_step(self, LF_CHARGEN_STEP_CLASS_LIST);
		lf_chargen_emit_message(self, "The questions did not point to a class; choose one.");
		return TRUE;
	}

	/* --- the suggestion waits for Yes or No (the step stays) --- */
	self->suggested_class = class_index;
	fallback = g_strdup_printf("%s.  Is this your class?",
	                           classic_career(self, class_index)->name);
	emit_record(self, LF_CHARGEN_TEXT_CLASS_DESCRIPTION + class_index, fallback);
	return TRUE;
}

gint
lf_chargen_get_suggested_class(LfChargen *self)
{
	g_return_val_if_fail(LF_IS_CHARGEN(self), -1);

	return self->step == LF_CHARGEN_STEP_CLASS_QUESTIONS ? self->suggested_class : -1;
}

/*
 * lf_chargen_confirm_suggested_class:
 * ConfirmDialog_OnButtonClick and CreateCharClassQuestions_OnClose:
 * "Yes" takes the class, "No" (noClassIndex) leads to the class list.
 */
gboolean
lf_chargen_confirm_suggested_class(
	LfChargen  *self,
	gboolean    accept,
	GError    **error
){
	gint class_index;

	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	class_index = lf_chargen_get_suggested_class(self);
	if (class_index < 0 || classic_career(self, class_index) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "confirm_suggested_class: the class questionnaire suggests no class "
		            "(step '%s')", lf_enum_to_nick(LF_TYPE_CHARGEN_STEP, (gint)self->step));
		return FALSE;
	}
	self->suggested_class = -1;
	if (!accept) {
		set_step(self, LF_CHARGEN_STEP_CLASS_LIST);
		return TRUE;
	}
	take_classic_class(self, class_index);
	self->skills_need_roll = TRUE;
	set_step(self, LF_CHARGEN_STEP_BIOGRAPHY_METHOD);
	return TRUE;
}

gboolean
lf_chargen_select_class(
	LfChargen  *self,
	gint        class_index,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_chargen_ensure_data(self, error) ||
	    !require_step(self, "select_class", LF_CHARGEN_STEP_CLASS_LIST, LF_CHARGEN_STEP_CLASS_LIST,
	                  error))
		return FALSE;
	if (class_index == -1) {
		self->document->is_custom = TRUE;
		set_step(self, LF_CHARGEN_STEP_CUSTOM_CLASS);
		return TRUE;
	}
	if (classic_career(self, class_index) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "select_class: no class %d (CLASS%02d.CFG)", class_index, class_index);
		return FALSE;
	}
	take_classic_class(self, class_index);
	self->skills_need_roll = TRUE;
	set_step(self, LF_CHARGEN_STEP_BIOGRAPHY_METHOD);
	return TRUE;
}

/*
 * lf_chargen_set_custom_class:
 * CreateCharCustomClassWindow_OnClose: a checked copy of the class
 * (advancement from the dagger, the name trimmed), the most similar
 * classic class for the biography, the reputation adjustments.
 */
gboolean
lf_chargen_set_custom_class(
	LfChargen   *self,
	LfCareer    *career,
	const gint  *reputation,
	GError     **error
){
	g_autoptr(LfCareer) copy = NULL;
	g_autoptr(GError) local = NULL;
	gint record;
	gint affinity;
	guint i;

	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(career != NULL, FALSE);
	g_return_val_if_fail(reputation != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_chargen_ensure_data(self, error) ||
	    !require_step(self, "set_custom_class", LF_CHARGEN_STEP_CUSTOM_CLASS,
	                  LF_CHARGEN_STEP_CUSTOM_CLASS, error))
		return FALSE;

	copy = lf_career_copy(career);
	if (copy->name != NULL)
		g_strstrip(copy->name);
	if (!lf_chargen_custom_validate(copy, reputation, &record, &local)) {
		emit_record(self, record, local->message);
		g_propagate_error(error, (GError *)g_steal_pointer(&local));
		return FALSE;
	}
	copy->advancement_multiplier =
		lf_chargen_custom_advancement(lf_chargen_custom_difficulty(copy));
	affinity = lf_chargen_custom_affinity(copy, self->classes);
	lf_character_document_set_career(self->document, copy, affinity, TRUE);
	for (i = 0; i < LF_SOCIAL_GROUP_COUNT; i++)
		self->document->reputation[i] = reputation[i];
	self->skills_need_roll = TRUE;
	set_step(self, LF_CHARGEN_STEP_BIOGRAPHY_METHOD);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* biography                                                           */
/* ------------------------------------------------------------------ */

/*
 * finish_biography:
 * The end of both biography paths: the reputation changes digested,
 * the backstory generated, effects and backstory stored.  Returns the
 * reputation note (NULL without a questionnaire) for the caller to emit
 * once the step changed, so the message box belongs to the next step.
 */
static gchar *
finish_biography(LfChargen *self)
{
	g_autofree gchar *note = NULL;
	g_auto(GStrv) backstory = NULL;
	g_autoptr(GPtrArray) effects = NULL;

	lf_chargen_data_digest_reputation(self);
	note = lf_chargen_data_reputation_message(self);
	backstory = lf_chargen_data_generate_backstory(self);
	effects = g_ptr_array_new();
	if (self->effects != NULL) {
		guint i;

		for (i = 0; i < self->effects->len; i++)
			g_ptr_array_add(effects, g_ptr_array_index(self->effects, i));
	}
	g_ptr_array_add(effects, NULL);
	lf_character_document_set_biography(self->document, (const gchar * const *)effects->pdata,
	                                    (const gchar * const *)backstory);
	return self->biog != NULL ? (gchar *)g_steal_pointer(&note) : NULL;
}

/* every question answered at random (StartNewGameWizard's autoBiog) */
static void
answer_randomly(LfChargen *self)
{
	LfRandom *random;
	guint question;

	random = lf_chargen_get_random(self);
	for (question = 0; self->biog != NULL &&
	     question < lf_biog_file_get_question_count(self->biog); question++) {
		const gchar * const *effects;
		guint count;
		guint answer;
		guint i;

		count = lf_biog_file_get_answer_count(self->biog, question);
		if (count == 0)
			continue;
		answer = (guint)lf_random_range(random, 0, (gint)count);
		effects = lf_biog_file_get_answer_effects(self->biog, question, answer);
		for (i = 0; effects != NULL && effects[i] != NULL; i++)
			lf_chargen_data_add_effect(self, effects[i], question);
	}
}

/*
 * start_biography:
 * CreateCharChooseBioWindow_OnClose: a random BIOG variant of the class
 * (classic data has only T0), the questionnaire loaded, the old answers
 * dropped.  Without a file the biography stays empty.
 */
static gboolean
start_biography(
	LfChargen  *self,
	gboolean    need_file,
	GError    **error
){
	g_autoptr(GArray) variants = NULL;
	g_autoptr(GError) local = NULL;
	gint variant;

	g_clear_object(&self->biog);
	g_clear_pointer(&self->effects, g_ptr_array_unref);
	memset(self->rep_changes, 0, sizeof(self->rep_changes));
	self->biography_question = 0;

	variants = lf_chargen_data_biography_variants(self, self->document->class_index);
	if (variants->len == 0) {
		if (need_file) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "no biography questionnaire BIOG%02dT?.TXT for this class",
			            self->document->class_index);
			return FALSE;
		}
		self->document->biography_index = 0;
		return TRUE;
	}
	variant = g_array_index(variants, gint,
	                        lf_random_range(lf_chargen_get_random(self), 0, (gint)variants->len));
	self->document->biography_index = variant;
	self->biog = lf_chargen_data_load_biog(self, self->document->class_index, variant, &local);
	if (self->biog == NULL) {
		if (need_file) {
			g_propagate_error(error, (GError *)g_steal_pointer(&local));
			return FALSE;
		}
		g_message("chargen: the biography is empty: %s", local->message);
	}
	return TRUE;
}

gboolean
lf_chargen_choose_biography_method(
	LfChargen  *self,
	gboolean    answer_questions,
	GError    **error
){
	g_autofree gchar *note = NULL;

	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_chargen_ensure_data(self, error) ||
	    !require_step(self, "choose_biography_method", LF_CHARGEN_STEP_BIOGRAPHY_METHOD,
	                  LF_CHARGEN_STEP_BIOGRAPHY_METHOD, error))
		return FALSE;
	if (!start_biography(self, answer_questions, error))
		return FALSE;
	self->skills_need_roll = TRUE;
	if (answer_questions) {
		set_step(self, LF_CHARGEN_STEP_BIOGRAPHY_QUESTIONS);
		return TRUE;
	}
	answer_randomly(self);
	note = finish_biography(self);
	set_step(self, LF_CHARGEN_STEP_NAME);
	lf_chargen_emit_message(self, note);
	return TRUE;
}

/* CreateCharBiography.AnswerButton_OnMouseClick */
gboolean
lf_chargen_answer_biography_question(
	LfChargen  *self,
	guint       answer,
	GError    **error
){
	g_autofree gchar *note = NULL;
	const gchar * const *effects;
	guint question;
	guint i;

	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_step(self, "answer_biography_question", LF_CHARGEN_STEP_BIOGRAPHY_QUESTIONS,
	                  LF_CHARGEN_STEP_BIOGRAPHY_QUESTIONS, error))
		return FALSE;
	question = self->biography_question;
	if (self->biog == NULL || answer >= lf_biog_file_get_answer_count(self->biog, question)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "answer_biography_question: question %u has no answer %u", question + 1,
		            answer);
		return FALSE;
	}
	effects = lf_biog_file_get_answer_effects(self->biog, question, answer);
	for (i = 0; effects != NULL && effects[i] != NULL; i++)
		lf_chargen_data_add_effect(self, effects[i], question);
	self->biography_question++;
	if (self->biography_question < lf_biog_file_get_question_count(self->biog))
		return TRUE;
	note = finish_biography(self);
	set_step(self, LF_CHARGEN_STEP_NAME);
	lf_chargen_emit_message(self, note);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* name, face, attributes, skills, reflexes                            */
/* ------------------------------------------------------------------ */

/* CreateCharNameSelect.RandomNameButton: DFRandom seeded afresh */
gchar *
lf_chargen_random_name(LfChargen *self)
{
	LfRandom *random;
	LfRaceTemplate *race;
	LfMobileGender gender;
	LfNameBank bank;

	g_return_val_if_fail(LF_IS_CHARGEN(self), NULL);

	if (!lf_chargen_ensure_data(self, NULL) || self->names == NULL)
		return NULL;
	random = lf_chargen_get_random(self);
	race = lf_chargen_get_race_template(self, self->document->race);
	bank = race != NULL ? race->name_bank : lf_name_generator_bank_for_race(self->document->race);
	gender = self->document->gender == LF_MOBILE_GENDER_FEMALE ? LF_MOBILE_GENDER_FEMALE
	                                                           : LF_MOBILE_GENDER_MALE;
	lf_random_classic_seed(random, lf_random_next_u32(random));
	return lf_name_generator_full_name(self->names, bank, gender, random);
}

gboolean
lf_chargen_set_name(
	LfChargen    *self,
	const gchar  *name,
	GError      **error
){
	g_autofree gchar *trimmed = NULL;

	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_step(self, "set_name", LF_CHARGEN_STEP_NAME, LF_CHARGEN_STEP_SUMMARY, error))
		return FALSE;
	trimmed = g_strstrip(g_strdup(name));
	if (!valid_name(trimmed)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "set_name: a name is 1 to %d printable characters", LF_CHARGEN_MAX_NAME_LENGTH);
		return FALSE;
	}
	lf_character_document_set_name(self->document, trimmed);
	if (self->step == LF_CHARGEN_STEP_NAME)
		set_step(self, LF_CHARGEN_STEP_FACE);
	return TRUE;
}

/*
 * lf_chargen_set_face:
 * FaceSelectWindow_OnClose -> SetAddBonusStatsWindow: the attributes
 * are rolled the first time and again only when the class changed.  At
 * the summary the face just changes.
 */
gboolean
lf_chargen_set_face(
	LfChargen  *self,
	gint        face_index,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_step(self, "set_face", LF_CHARGEN_STEP_FACE, LF_CHARGEN_STEP_SUMMARY, error))
		return FALSE;
	if (face_index < 0 || face_index >= LF_CHARGEN_FACE_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "set_face: no face %d (0 .. %d)",
		            face_index, LF_CHARGEN_FACE_COUNT - 1);
		return FALSE;
	}
	self->document->face_index = face_index;
	if (self->step == LF_CHARGEN_STEP_SUMMARY)
		return TRUE;
	if (self->rolled_for == NULL || self->rolled_for != self->document->career)
		roll_attributes(self);
	set_step(self, LF_CHARGEN_STEP_BONUS_STATS);
	return TRUE;
}

gboolean
lf_chargen_reroll_attributes(
	LfChargen  *self,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_step(self, "reroll_attributes", LF_CHARGEN_STEP_BONUS_STATS,
	                  LF_CHARGEN_STEP_BONUS_STATS, error))
		return FALSE;
	roll_attributes(self);
	return TRUE;
}

gboolean
lf_chargen_save_roll(
	LfChargen  *self,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);

	if (!require_step(self, "save_roll", LF_CHARGEN_STEP_BONUS_STATS, LF_CHARGEN_STEP_BONUS_STATS,
	                  error))
		return FALSE;
	memcpy(self->saved_starting, self->document->starting_attributes, sizeof(self->saved_starting));
	memcpy(self->saved_working, self->document->working_attributes, sizeof(self->saved_working));
	self->saved_pool = self->document->bonus_attribute_points;
	self->roll_saved = TRUE;
	return TRUE;
}

gboolean
lf_chargen_load_roll(
	LfChargen  *self,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);

	if (!require_step(self, "load_roll", LF_CHARGEN_STEP_BONUS_STATS, LF_CHARGEN_STEP_BONUS_STATS,
	                  error))
		return FALSE;
	if (!self->roll_saved) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "load_roll: no roll was saved");
		return FALSE;
	}
	memcpy(self->document->starting_attributes, self->saved_starting, sizeof(self->saved_starting));
	memcpy(self->document->working_attributes, self->saved_working, sizeof(self->saved_working));
	self->document->bonus_attribute_points = self->saved_pool;
	return TRUE;
}

/*
 * lf_chargen_add_attribute_points:
 * StatsRollout's spinner, a whole amount at once: up takes points from
 * the pool up to the maximum attribute, down never goes below the
 * rolled value.  Nothing changes when the whole amount does not fit.
 */
gboolean
lf_chargen_add_attribute_points(
	LfChargen    *self,
	LfAttribute   attribute,
	gint          points,
	GError      **error
){
	LfCharacterDocument *doc;
	gint value;

	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_step(self, "add_attribute_points", LF_CHARGEN_STEP_BONUS_STATS,
	                  LF_CHARGEN_STEP_SUMMARY, error))
		return FALSE;
	if ((guint)attribute >= LF_ATTRIBUTE_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "add_attribute_points: no attribute %d",
		            (gint)attribute);
		return FALSE;
	}
	doc = self->document;
	value = doc->working_attributes[attribute] + points;
	if (points > doc->bonus_attribute_points || value > LF_FORMULAS_MAX_STAT_VALUE ||
	    value < doc->starting_attributes[attribute]) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "add_attribute_points: %+d does not fit (%d bonus points, value %d, rolled %d)",
		            points, doc->bonus_attribute_points, doc->working_attributes[attribute],
		            doc->starting_attributes[attribute]);
		return FALSE;
	}
	doc->working_attributes[attribute] = value;
	doc->bonus_attribute_points -= points;
	return TRUE;
}

/* SkillsRollout.AddSkillPoint / RemoveSkillPoint, a whole amount at once */
gboolean
lf_chargen_add_skill_points(
	LfChargen  *self,
	LfSkill     skill,
	gint        points,
	GError    **error
){
	LfCharacterDocument *doc;
	gint group;
	gint value;

	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_step(self, "add_skill_points", LF_CHARGEN_STEP_BONUS_SKILLS,
	                  LF_CHARGEN_STEP_SUMMARY, error))
		return FALSE;
	group = lf_chargen_skill_group(self, skill);
	if (group < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "add_skill_points: skill %d is not a primary, major or minor skill of the class",
		            (gint)skill);
		return FALSE;
	}
	doc = self->document;
	value = doc->working_skills[skill] + points;
	if (points > self->skill_pools[group] || value > 100 || value < doc->starting_skills[skill]) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "add_skill_points: %+d does not fit (%d points left, value %d, rolled %d)",
		            points, self->skill_pools[group], doc->working_skills[skill],
		            doc->starting_skills[skill]);
		return FALSE;
	}
	doc->working_skills[skill] = value;
	self->skill_pools[group] -= points;
	return TRUE;
}

gboolean
lf_chargen_select_reflexes(
	LfChargen   *self,
	LfReflexes   reflexes,
	GError     **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_step(self, "select_reflexes", LF_CHARGEN_STEP_REFLEXES, LF_CHARGEN_STEP_SUMMARY,
	                  error))
		return FALSE;
	if (reflexes < LF_REFLEXES_VERY_HIGH || reflexes > LF_REFLEXES_VERY_LOW) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "select_reflexes: no reflexes %d",
		            (gint)reflexes);
		return FALSE;
	}
	self->document->reflexes = reflexes;
	if (self->step == LF_CHARGEN_STEP_REFLEXES)
		set_step(self, LF_CHARGEN_STEP_SUMMARY);
	return TRUE;
}

gboolean
lf_chargen_has_path_page(LfChargen *self)
{
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);

	return option_on(self, "progression-leveling-choice") ||
	       option_on(self, "progression-specialisations");
}

/*
 * lf_chargen_set_path:
 * M11 (U11.4): the path page.  The leveling mode is free only with
 * progression.leveling-choice (else it must stay the default), a
 * specialisation needs progression.specialisations.
 */
gboolean
lf_chargen_set_path(
	LfChargen         *self,
	LfLevelingMode     leveling,
	LfSpecialisation   specialisation,
	GError           **error
){
	LfConfig *config;
	LfLevelingMode fixed;

	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_step(self, "set_path", LF_CHARGEN_STEP_REFLEXES, LF_CHARGEN_STEP_SUMMARY, error))
		return FALSE;
	if (leveling != LF_LEVELING_MODE_CLASSIC && leveling != LF_LEVELING_MODE_REMASTERED) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "set_path: no leveling mode %d",
		            (gint)leveling);
		return FALSE;
	}
	if ((gint)specialisation < LF_SPECIALISATION_NONE ||
	    specialisation > LF_SPECIALISATION_THAUMATURGY) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "set_path: no specialisation %d",
		            (gint)specialisation);
		return FALSE;
	}
	config = config_of(self);
	fixed = LF_LEVELING_MODE_CLASSIC;
	if (config != NULL)
		g_object_get(config, "progression-leveling", &fixed, NULL);
	if (leveling != fixed && !option_on(self, "progression-leveling-choice")) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "set_path: progression.leveling-choice is off (the mode is %s)",
		            lf_enum_to_nick(LF_TYPE_LEVELING_MODE, (gint)fixed));
		return FALSE;
	}
	if (specialisation != LF_SPECIALISATION_NONE && !option_on(self, "progression-specialisations")) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "set_path: progression.specialisations is off");
		return FALSE;
	}
	self->document->leveling = leveling;
	self->document->specialisation = specialisation;
	return TRUE;
}

/* "You must distribute your bonus points" */
static gboolean
points_left(
	LfChargen    *self,
	const gchar  *function,
	gboolean      attributes,
	gboolean      skills,
	GError      **error
){
	gboolean left;

	left = attributes && self->document->bonus_attribute_points > 0;
	if (skills)
		left = left || self->skill_pools[0] > 0 || self->skill_pools[1] > 0 ||
		       self->skill_pools[2] > 0;
	if (!left)
		return FALSE;
	emit_record(self, LF_CHARGEN_TEXT_DISTRIBUTE_POINTS, "You must distribute your bonus points.");
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: bonus points are left to distribute",
	            function);
	return TRUE;
}

gboolean
lf_chargen_next(
	LfChargen  *self,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_step(self, "next", LF_CHARGEN_STEP_BONUS_STATS, LF_CHARGEN_STEP_BONUS_SKILLS,
	                  error))
		return FALSE;
	if (self->step == LF_CHARGEN_STEP_BONUS_STATS) {
		if (points_left(self, "next", TRUE, FALSE, error))
			return FALSE;
		if (self->skills_need_roll)
			roll_skills(self);
		set_step(self, LF_CHARGEN_STEP_BONUS_SKILLS);
		return TRUE;
	}
	if (points_left(self, "next", FALSE, TRUE, error))
		return FALSE;
	set_step(self, LF_CHARGEN_STEP_REFLEXES);
	return TRUE;
}

/* CreateCharSummary.OkButton, then the document is checked and handed out */
gboolean
lf_chargen_accept(
	LfChargen  *self,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!require_step(self, "accept", LF_CHARGEN_STEP_SUMMARY, LF_CHARGEN_STEP_SUMMARY, error) ||
	    points_left(self, "accept", TRUE, TRUE, error) ||
	    !lf_character_document_validate(self->document, error))
		return FALSE;
	set_step(self, LF_CHARGEN_STEP_DONE);
	g_signal_emit(self, signals[SIGNAL_FINISHED], 0, self->document);
	return TRUE;
}

/*
 * lf_chargen_back:
 * The cancel branches of StartNewGameWizard's *_OnClose handlers; the
 * summary's back is its Restart button.
 */
gboolean
lf_chargen_back(LfChargen *self)
{
	LfChargenStep previous;

	g_return_val_if_fail(LF_IS_CHARGEN(self), FALSE);

	switch (self->step) {
	case LF_CHARGEN_STEP_RACE:
		g_signal_emit(self, signals[SIGNAL_CANCELLED], 0);
		return FALSE;
	case LF_CHARGEN_STEP_GENDER:
	case LF_CHARGEN_STEP_CLASS_LIST:
	case LF_CHARGEN_STEP_SUMMARY:
		previous = LF_CHARGEN_STEP_RACE;
		break;
	case LF_CHARGEN_STEP_CLASS_METHOD:
		previous = LF_CHARGEN_STEP_GENDER;
		break;
	case LF_CHARGEN_STEP_CLASS_QUESTIONS:
		previous = LF_CHARGEN_STEP_CLASS_METHOD;
		break;
	case LF_CHARGEN_STEP_CUSTOM_CLASS:
	case LF_CHARGEN_STEP_BIOGRAPHY_METHOD:
		previous = LF_CHARGEN_STEP_CLASS_LIST;
		break;
	case LF_CHARGEN_STEP_BIOGRAPHY_QUESTIONS:
	case LF_CHARGEN_STEP_NAME:
		previous = LF_CHARGEN_STEP_BIOGRAPHY_METHOD;
		break;
	case LF_CHARGEN_STEP_FACE:
		previous = LF_CHARGEN_STEP_NAME;
		break;
	case LF_CHARGEN_STEP_BONUS_STATS:
		previous = LF_CHARGEN_STEP_FACE;
		break;
	case LF_CHARGEN_STEP_BONUS_SKILLS:
		previous = LF_CHARGEN_STEP_BONUS_STATS;
		break;
	case LF_CHARGEN_STEP_REFLEXES:
		previous = LF_CHARGEN_STEP_BONUS_SKILLS;
		break;
	case LF_CHARGEN_STEP_DONE:
	default:
		return FALSE;
	}
	if (previous == LF_CHARGEN_STEP_RACE)
		self->document->race = LF_RACE_NONE;
	if (self->step == LF_CHARGEN_STEP_CUSTOM_CLASS)
		self->document->is_custom = FALSE;
	set_step(self, previous);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* a random character                                                  */
/* ------------------------------------------------------------------ */

/* spreads the bonus attribute points one by one over random attributes */
static void
spread_attribute_points(LfChargen *self)
{
	LfCharacterDocument *doc;
	LfRandom *random;
	guint guard;
	gint a;

	doc = self->document;
	random = lf_chargen_get_random(self);
	for (guard = 0; doc->bonus_attribute_points > 0 && guard < 1000; guard++) {
		a = lf_random_range(random, 0, LF_ATTRIBUTE_COUNT);
		if (doc->working_attributes[a] >= LF_FORMULAS_MAX_STAT_VALUE)
			continue;
		doc->working_attributes[a]++;
		doc->bonus_attribute_points--;
	}
	/* every attribute at the maximum: the leftovers are dropped */
	doc->bonus_attribute_points = 0;
}

/* spreads each group's bonus points over the group's skills */
static void
spread_skill_points(LfChargen *self)
{
	LfCharacterDocument *doc;
	LfCareer *career;
	LfRandom *random;
	LfSkill skills[6];
	guint count;
	guint group;
	guint guard;
	guint i;

	doc = self->document;
	career = doc->career;
	random = lf_chargen_get_random(self);
	for (group = 0; group < LF_CHARGEN_GROUP_COUNT; group++) {
		count = 0;
		for (i = 0; i < (group == LF_CHARGEN_GROUP_MINOR ? 6u : 3u); i++) {
			LfSkill skill;

			skill = group == LF_CHARGEN_GROUP_PRIMARY ? career->primary_skills[i]
			      : group == LF_CHARGEN_GROUP_MAJOR ? career->major_skills[i]
			      : career->minor_skills[i];
			if (skill >= 0 && skill < LF_SKILL_COUNT)
				skills[count++] = skill;
		}
		for (guard = 0; count > 0 && self->skill_pools[group] > 0 && guard < 1000; guard++) {
			LfSkill skill;

			skill = skills[lf_random_range(random, 0, (gint)count)];
			if (doc->working_skills[skill] >= 100)
				continue;
			doc->working_skills[skill]++;
			self->skill_pools[group]--;
		}
		self->skill_pools[group] = 0;
	}
}

/*
 * lf_chargen_roll_random:
 * start.skip-chargen: every choice drawn from the session's random
 * source, in the wizard's order, then the same checks as accept.
 */
LfCharacterDocument *
lf_chargen_roll_random(
	LfChargen  *self,
	GError    **error
){
	g_autofree gchar *note = NULL;
	g_autoptr(GArray) classes = NULL;
	g_autofree gchar *name = NULL;
	LfRandom *random;
	LfRaceTemplate *race;
	gint class_index;
	guint i;

	g_return_val_if_fail(LF_IS_CHARGEN(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!lf_chargen_ensure_data(self, error))
		return NULL;
	random = lf_chargen_get_random(self);

	/* --- a fresh document --- */
	lf_character_document_unref(self->document);
	self->document = lf_character_document_new();
	default_path(self);
	g_clear_pointer(&self->rolled_for, lf_career_unref);
	self->roll_saved = FALSE;

	/* --- race, gender, a classic class --- */
	self->document->race = (LfRace)lf_random_range_inclusive(random, LF_RACE_BRETON,
	                                                         LF_RACE_ARGONIAN);
	self->document->gender = lf_random_range(random, 0, 2) == 0 ? LF_MOBILE_GENDER_MALE
	                                                            : LF_MOBILE_GENDER_FEMALE;
	classes = g_array_new(FALSE, FALSE, sizeof(gint));
	for (i = 0; i < LF_CHARGEN_CLASSIC_CLASSES; i++) {
		gint index;

		index = (gint)i;
		if (classic_career(self, index) != NULL)
			g_array_append_val(classes, index);
	}
	class_index = g_array_index(classes, gint, lf_random_range(random, 0, (gint)classes->len));
	take_classic_class(self, class_index);

	/* --- the biography, answered at random (its note is a message) --- */
	start_biography(self, FALSE, NULL);
	answer_randomly(self);
	note = finish_biography(self);
	lf_chargen_emit_message(self, note);

	/* --- name and face --- */
	name = lf_chargen_random_name(self);
	if (name == NULL || !valid_name(name)) {
		race = lf_chargen_get_race_template(self, self->document->race);
		g_free(name);
		name = g_strdup_printf("%s Adventurer", race != NULL && race->name != NULL ? race->name : "");
		g_strstrip(name);
	}
	lf_character_document_set_name(self->document, name);
	self->document->face_index = lf_random_range(random, 0, LF_CHARGEN_FACE_COUNT);

	/* --- attributes, skills, reflexes --- */
	roll_attributes(self);
	spread_attribute_points(self);
	roll_skills(self);
	spread_skill_points(self);
	self->document->reflexes = LF_REFLEXES_AVERAGE;

	if (!lf_character_document_validate(self->document, error))
		return NULL;
	set_step(self, LF_CHARGEN_STEP_DONE);
	g_signal_emit(self, signals[SIGNAL_FINISHED], 0, self->document);
	return self->document;
}
