/*
 * lf-class-file.c - CLASS*.CFG / ENEMY*.CFG career records
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The record layout (ClassFile.ReadFile), the decoding of its bitfields
 * (DFCareer.StructureData) and the questionnaire lookup in CLASSES.DAT
 * (CreateCharClassQuestions.GetHeaderIndex / GetClassIndex) are ported
 * from Daggerfall Unity (MIT):
 *
 *   Copyright (C) 2009-2023 Daggerfall Workshop
 *   http://www.dfworkshop.net, https://github.com/Interkarma/daggerfall-unity
 *   Original Author: Gavin Clayton (interkarma@dfworkshop.net)
 *   Permission is hereby granted, free of charge, to any person obtaining a
 *   copy of this software ... (MIT License; full text in docs/licenses.org)
 *
 * See docs/formats/class.org for the byte layout and the decisions taken
 * where the shipped data holds values Daggerfall Unity only tolerates.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

#include "formats/lf-bin-reader-private.h"

/* --- LfCareer (boxed, reference counted) --- */

G_DEFINE_BOXED_TYPE(LfCareer, lf_career, lf_career_ref, lf_career_unref)

/*
 * lf_career_new:
 * Every attribute 50, no skills, every tolerance normal, multipliers 1.0
 * (implemented by the contract: tests and scripts build careers by hand).
 */
LfCareer *
lf_career_new(void)
{
	LfCareer *self;
	guint i;

	self = g_new0(LfCareer, 1);
	self->ref_count = 1;
	self->advancement_multiplier = 1.0;
	self->spell_point_multiplier_value = 1.0;
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		self->attributes[i] = 50;
	for (i = 0; i < G_N_ELEMENTS(self->primary_skills); i++)
		self->primary_skills[i] = LF_SKILL_NONE;
	for (i = 0; i < G_N_ELEMENTS(self->major_skills); i++)
		self->major_skills[i] = LF_SKILL_NONE;
	for (i = 0; i < G_N_ELEMENTS(self->minor_skills); i++)
		self->minor_skills[i] = LF_SKILL_NONE;
	return self;
}

LfCareer *
lf_career_ref(LfCareer *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	g_atomic_int_inc(&self->ref_count);
	return self;
}

/* NULL is ignored: class arrays keep NULL for missing CLASSnn.CFG */
void
lf_career_unref(LfCareer *self)
{
	if (self == NULL)
		return;
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->name);
	g_free(self);
}

/* a deep copy with its own reference count */
LfCareer *
lf_career_copy(const LfCareer *self)
{
	LfCareer *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = (LfCareer *)g_memdup2(self, sizeof(LfCareer));
	copy->name = g_strdup(self->name);
	copy->ref_count = 1;
	return copy;
}

gboolean
lf_career_has_skill(
	const LfCareer *self,
	LfSkill         skill
){
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);

	if (skill == LF_SKILL_NONE)
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS(self->primary_skills); i++) {
		if (self->primary_skills[i] == skill)
			return TRUE;
	}
	for (i = 0; i < G_N_ELEMENTS(self->major_skills); i++) {
		if (self->major_skills[i] == skill)
			return TRUE;
	}
	for (i = 0; i < G_N_ELEMENTS(self->minor_skills); i++) {
		if (self->minor_skills[i] == skill)
			return TRUE;
	}
	return FALSE;
}

/* --- LfClassFile --- */

struct _LfClassFile {
	GObject   parent_instance;

	LfCareer *career;   /* owned */
};

G_DEFINE_FINAL_TYPE(LfClassFile, lf_class_file, G_TYPE_OBJECT)

static void
lf_class_file_finalize(GObject *object)
{
	LfClassFile *self;

	self = LF_CLASS_FILE(object);
	g_clear_pointer(&self->career, lf_career_unref);
	G_OBJECT_CLASS(lf_class_file_parent_class)->finalize(object);
}

static void
lf_class_file_class_init(LfClassFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_class_file_finalize;
}

static void
lf_class_file_init(LfClassFile *self)
{
	self->career = lf_career_new();
}

LfCareer *
lf_class_file_get_career(LfClassFile *self)
{
	g_return_val_if_fail(LF_IS_CLASS_FILE(self), NULL);

	return self->career;
}

/*
 * lf_class_file_find_class:
 * Implemented by the contract (start.quick-class resolution needs it).
 */
gint
lf_class_file_find_class(
	GPtrArray   *classes,
	const gchar *name
){
	guint i;

	if (classes == NULL || name == NULL)
		return -1;
	for (i = 0; i < classes->len; i++) {
		LfCareer *career;

		career = (LfCareer *)g_ptr_array_index(classes, i);
		if (career != NULL && career->name != NULL &&
		    g_ascii_strcasecmp(career->name, name) == 0)
			return (gint)i;
	}
	return -1;
}

/* --- career decoding (DFU ClassFile.ReadFile + DFCareer.StructureData) --- */

/* bits of the ability / spell point bitfield (DFCareer.SpecialAbilityFlags) */
#define LF_CAREER_ABILITY_ACUTE_HEARING   (0x01)
#define LF_CAREER_ABILITY_ATHLETICISM     (0x02)
#define LF_CAREER_ABILITY_ADRENALINE_RUSH (0x04)
#define LF_CAREER_ABILITY_NO_REGEN_SP     (0x08)
#define LF_CAREER_ABILITY_SUN_DAMAGE      (0x10)
#define LF_CAREER_ABILITY_HOLY_DAMAGE     (0x20)

/* the bounds of the advancement multiplier the classic class maker allows */
#define LF_CAREER_ADVANCEMENT_MIN (0.3)
#define LF_CAREER_ADVANCEMENT_MAX (3.0)

/*
 * decode_tolerance:
 * DFCareer.GetTolerance: the four flag bytes are tested in a fixed
 * order, so a flag set in several masks resolves to the first match
 * (resistant, immune, low tolerance, critical weakness).
 */
static LfTolerance
decode_tolerance(
	const guint8 *flags,
	guint         bit
){
	if ((flags[0] & bit) != 0)
		return LF_TOLERANCE_RESISTANT;
	if ((flags[1] & bit) != 0)
		return LF_TOLERANCE_IMMUNE;
	if ((flags[2] & bit) != 0)
		return LF_TOLERANCE_LOW_TOLERANCE;
	if ((flags[3] & bit) != 0)
		return LF_TOLERANCE_CRITICAL_WEAKNESS;
	return LF_TOLERANCE_NORMAL;
}

/*
 * decode_attack_modifier:
 * DFCareer.GetAttackModifier: the low nibble holds the bonus bits
 * (undead, daedra, humanoid, animals), the high nibble the phobias;
 * a bonus wins over a phobia of the same group.
 */
static LfAttackModifier
decode_attack_modifier(
	guint8 flags,
	guint  group
){
	if ((flags & (1u << group)) != 0)
		return LF_ATTACK_MODIFIER_BONUS;
	if ((flags & (0x10u << group)) != 0)
		return LF_ATTACK_MODIFIER_PHOBIA;
	return LF_ATTACK_MODIFIER_NORMAL;
}

/*
 * decode_skill:
 * A classic skill number; anything outside 0 .. LF_SKILL_COUNT - 1 is
 * no skill (two shipped records hold such bytes; DFU keeps them as
 * invalid enum values that never match a skill).
 */
static LfSkill
decode_skill(guint8 value)
{
	if (value >= (guint8)LF_SKILL_COUNT)
		return LF_SKILL_NONE;
	return (LfSkill)value;
}

/*
 * decode_spell_point_multiplier:
 * DFCareer.GetSpellPointMultiplierValue for the six classic codes.
 * Returns FALSE for the two codes no class uses (24, 28): DFU would
 * silently read them as 3.0.
 */
static gboolean
decode_spell_point_multiplier(
	gint     code,
	gdouble *out_value
){
	switch (code) {
	case 0:
		*out_value = 3.0;
		return TRUE;
	case 4:
		*out_value = 2.0;
		return TRUE;
	case 8:
		*out_value = 1.75;
		return TRUE;
	case 12:
		*out_value = 1.5;
		return TRUE;
	case 16:
		*out_value = 1.0;
		return TRUE;
	case 20:
		*out_value = 0.5;
		return TRUE;
	default:
		return FALSE;
	}
}

/*
 * decode_name:
 * FileProxy.ReadCStringSkip(reader, 0, 16): the name ends at the first
 * NUL; the rest of the field is ignored.  Returns NULL for an empty name
 * or one with control characters (not a career record).  Bytes above
 * 0x7f are kept and made valid UTF-8 as the other readers do.
 */
static gchar *
decode_name(const guint8 *field)
{
	gsize length;
	gsize i;

	for (length = 0; length < LF_CAREER_NAME_SIZE && field[length] != 0; length++)
		;
	if (length == 0)
		return NULL;
	for (i = 0; i < length; i++) {
		if (field[i] < 0x20 || field[i] == 0x7f)
			return NULL;
	}
	return g_utf8_make_valid((const gchar *)field, (gssize)length);
}

/*
 * lf_career_new_from_data:
 * Reads the 74-byte record with the bounds-checked reader, then
 * structures it field by field in DFCareer.StructureData's order.  Every
 * rejection names the field and value so a bad mod file is easy to fix.
 */
LfCareer *
lf_career_new_from_data(
	const guint8  *data,
	gsize          length,
	GError       **error
){
	g_autoptr(LfCareer) career = NULL;
	LfBinReader reader;
	const guint8 *tolerance_flags;
	const guint8 *name_field;
	guint16 ability;
	guint8 rapid_healing;
	guint8 regeneration;
	guint8 spell_absorption;
	guint8 attack_flags;
	guint16 forbidden_materials;
	guint8 a;
	guint8 b;
	guint8 c;
	guint32 was;
	guint8 skills[12];
	guint16 hit_points;
	guint32 advancement;
	gdouble value;
	gint spell_code;
	guint i;

	g_return_val_if_fail(data != NULL || length == 0, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (length < LF_CAREER_RECORD_SIZE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "career record is %" G_GSIZE_FORMAT " bytes, expected %d",
		            length, LF_CAREER_RECORD_SIZE);
		return NULL;
	}

	/* bytes 0 .. 73 exactly as ClassFile.ReadFile reads them */
	lf_bin_reader_init(&reader, data, LF_CAREER_RECORD_SIZE);
	tolerance_flags = lf_bin_reader_bytes(&reader, 4);
	ability = lf_bin_reader_u16(&reader);
	rapid_healing = lf_bin_reader_u8(&reader);
	regeneration = lf_bin_reader_u8(&reader);
	(void)lf_bin_reader_u8(&reader);                /* unknown1 (Ranger: 8) */
	spell_absorption = lf_bin_reader_u8(&reader);
	attack_flags = lf_bin_reader_u8(&reader);
	forbidden_materials = lf_bin_reader_u16(&reader);
	a = lf_bin_reader_u8(&reader);
	b = lf_bin_reader_u8(&reader);
	c = lf_bin_reader_u8(&reader);
	for (i = 0; i < G_N_ELEMENTS(skills); i++)
		skills[i] = lf_bin_reader_u8(&reader);
	name_field = lf_bin_reader_bytes(&reader, LF_CAREER_NAME_SIZE);
	(void)lf_bin_reader_skip(&reader, 8);           /* unknown2, always 0 */
	hit_points = lf_bin_reader_u16(&reader);
	advancement = lf_bin_reader_u32(&reader);
	career = lf_career_new();
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		career->attributes[i] = (gint)lf_bin_reader_u16(&reader);
	if (!lf_bin_reader_check(&reader, "career record", error))
		return NULL;
	memcpy(career->raw, data, LF_CAREER_RECORD_SIZE);

	/* the name: a career without one is not a career */
	career->name = decode_name(name_field);
	if (career->name == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "career record has an empty or unprintable name");
		return NULL;
	}

	/* skills: primary 3, major 3, minor 6 */
	for (i = 0; i < 3; i++) {
		career->primary_skills[i] = decode_skill(skills[i]);
		career->major_skills[i] = decode_skill(skills[3 + i]);
	}
	for (i = 0; i < 6; i++)
		career->minor_skills[i] = decode_skill(skills[6 + i]);

	career->hit_points_per_level = (gint)hit_points;

	/* 16.16 fixed point, rounded to two decimals ("{0:0.00}") */
	value = (gdouble)(advancement >> 16) + (gdouble)(advancement & 0xffff) / 65536.0;
	value = floor(value * 100.0 + 0.5) / 100.0;
	if (value < LF_CAREER_ADVANCEMENT_MIN || value > LF_CAREER_ADVANCEMENT_MAX) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "career \"%s\": advancement multiplier %.2f (raw 0x%08x) is outside %.1f .. %.1f",
		            career->name, value, advancement,
		            LF_CAREER_ADVANCEMENT_MIN, LF_CAREER_ADVANCEMENT_MAX);
		return NULL;
	}
	career->advancement_multiplier = value;

	/* tolerances: one bit per LfResistance in each of the four masks */
	for (i = 0; i < 7; i++)
		career->tolerances[i] = decode_tolerance(tolerance_flags, 1u << i);

	/*
	 * the 24-bit weapon/armor/shield field is stored as bytes a, b, c and
	 * assembled as (a << 16) | (c << 8) | b
	 */
	was = ((guint32)a << 16) | ((guint32)c << 8) | (guint32)b;
	career->forbidden_materials = (guint)forbidden_materials;
	career->forbidden_shields = (guint)((was >> 9) & 0x0f);
	career->forbidden_armors = (guint)((was >> 6) & 0x07);
	career->forbidden_proficiencies = (guint)(was & 0x3f);
	career->expert_proficiencies = (guint)((was >> 16) & 0x3f);
	for (i = 0; i < 6; i++) {
		if ((career->forbidden_proficiencies & (1u << i)) != 0)
			career->proficiencies[i] = LF_PROFICIENCY_FORBIDDEN;
		else if ((career->expert_proficiencies & (1u << i)) != 0)
			career->proficiencies[i] = LF_PROFICIENCY_EXPERT;
		else
			career->proficiencies[i] = LF_PROFICIENCY_NORMAL;
	}

	/* spell points and magery */
	spell_code = (gint)((ability & 0x1c00) >> 8);
	if (!decode_spell_point_multiplier(spell_code, &career->spell_point_multiplier_value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "career \"%s\": spell point multiplier code %d is not a classic code",
		            career->name, spell_code);
		return NULL;
	}
	career->spell_point_multiplier = spell_code;
	career->darkness_powered_magery = (guint)((ability & 0x0300) >> 8);
	career->light_powered_magery = (guint)((ability & 0x00c0) >> 6);
	career->spell_absorption = (guint)spell_absorption;

	/* special abilities share the low byte of the same field */
	career->no_regen_spell_points = (ability & LF_CAREER_ABILITY_NO_REGEN_SP) != 0;
	career->acute_hearing = (ability & LF_CAREER_ABILITY_ACUTE_HEARING) != 0;
	career->athleticism = (ability & LF_CAREER_ABILITY_ATHLETICISM) != 0;
	career->adrenaline_rush = (ability & LF_CAREER_ABILITY_ADRENALINE_RUSH) != 0;
	career->regeneration = (guint)regeneration;
	career->rapid_healing = (guint)rapid_healing;
	career->damage_from_sunlight = (ability & LF_CAREER_ABILITY_SUN_DAMAGE) != 0;
	career->damage_from_holy_places = (ability & LF_CAREER_ABILITY_HOLY_DAMAGE) != 0;

	/* attack modifiers: DFCareer.EnemyGroups undead, daedra, humanoid, animals */
	career->undead_attack_modifier = decode_attack_modifier(attack_flags, 0);
	career->daedra_attack_modifier = decode_attack_modifier(attack_flags, 1);
	career->humanoid_attack_modifier = decode_attack_modifier(attack_flags, 2);
	career->animals_attack_modifier = decode_attack_modifier(attack_flags, 3);

	return (LfCareer *)g_steal_pointer(&career);
}

/* --- LfClassFile constructors --- */

/* a class file around a decoded career (takes ownership) */
static LfClassFile *
class_file_new_with_career(LfCareer *career)
{
	LfClassFile *self;

	self = (LfClassFile *)g_object_new(LF_TYPE_CLASS_FILE, NULL);
	lf_career_unref(self->career);
	self->career = career;
	return self;
}

/*
 * lf_class_file_new_from_bytes:
 * A CLASSnn.CFG is exactly one record; a different size means a
 * different file and is rejected rather than read in part.
 */
LfClassFile *
lf_class_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	LfCareer *career;
	const guint8 *data;
	gsize size;

	g_return_val_if_fail(bytes != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	data = (const guint8 *)g_bytes_get_data(bytes, &size);
	if (size != LF_CAREER_RECORD_SIZE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "class file is %" G_GSIZE_FORMAT " bytes, expected %d",
		            size, LF_CAREER_RECORD_SIZE);
		return NULL;
	}
	career = lf_career_new_from_data(data, size, error);
	if (career == NULL)
		return NULL;
	return class_file_new_with_career(career);
}

/* reads @path whole; read failures become LF_ERROR_IO */
static GBytes *
read_file_bytes(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	gchar *contents;
	gsize length;

	if (!g_file_get_contents(path, &contents, &length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s", local->message);
		return NULL;
	}
	return g_bytes_new_take(contents, length);
}

/* lf_class_file_new_from_file: errors name the file */
LfClassFile *
lf_class_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *base = NULL;
	LfClassFile *self;

	g_return_val_if_fail(path != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	bytes = read_file_bytes(path, error);
	if (bytes == NULL)
		return NULL;
	self = lf_class_file_new_from_bytes(bytes, &local);
	if (self == NULL) {
		base = g_path_get_basename(path);
		g_set_error(error, local->domain, local->code, "%s: %s", base, local->message);
		return NULL;
	}
	return self;
}

/*
 * lf_class_file_load_classes:
 * CLASS00.CFG .. CLASS18.CFG looked up case-insensitively in ARENA2.
 * Holes stay NULL so element n is class n; one malformed file fails the
 * whole call so a broken install is noticed instead of half-loaded.
 */
GPtrArray *
lf_class_file_load_classes(
	LfVfs   *vfs,
	GError **error
){
	g_autoptr(GPtrArray) classes = NULL;
	guint found;
	guint i;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	classes = g_ptr_array_new_full(LF_CLASS_FILE_CLASS_COUNT, (GDestroyNotify)lf_career_unref);
	found = 0;
	for (i = 0; i < LF_CLASS_FILE_CLASS_COUNT; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *path = NULL;
		g_autoptr(LfClassFile) file = NULL;

		name = g_strdup_printf("CLASS%02u.CFG", i);
		path = lf_vfs_find_arena2(vfs, name);
		if (path == NULL) {
			g_ptr_array_add(classes, NULL);
			continue;
		}
		file = lf_class_file_new_from_file(path, error);
		if (file == NULL)
			return NULL;
		g_ptr_array_add(classes, lf_career_ref(file->career));
		found++;
	}
	if (found == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "no CLASSnn.CFG file in %s", lf_vfs_get_arena2_path(vfs));
		return NULL;
	}
	return (GPtrArray *)g_steal_pointer(&classes);
}

/* --- CLASSES.DAT (character creation questionnaire) --- */

#define LF_CLASS_QUESTIONNAIRE_HEADER  (18)   /* class bytes */
#define LF_CLASS_QUESTIONNAIRE_TRIPLES (66)   /* answer triples */

/*
 * lf_class_file_questionnaire_class:
 * CreateCharClassQuestions.GetHeaderIndex: the first triple equal to the
 * counts selects header byte index / 4; GetClassIndex masks the high
 * nibble of header bytes 4 .. 17.
 */
gint
lf_class_file_questionnaire_class(
	GBytes  *classes_dat,
	guint    warrior,
	guint    rogue,
	guint    mage,
	GError **error
){
	const guint8 *data;
	gsize size;
	guint i;

	g_return_val_if_fail(classes_dat != NULL, -1);
	g_return_val_if_fail(error == NULL || *error == NULL, -1);

	data = (const guint8 *)g_bytes_get_data(classes_dat, &size);
	if (size < LF_CLASS_QUESTIONNAIRE_SIZE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "CLASSES.DAT is %" G_GSIZE_FORMAT " bytes, expected %d",
		            size, LF_CLASS_QUESTIONNAIRE_SIZE);
		return -1;
	}
	for (i = 0; i < LF_CLASS_QUESTIONNAIRE_TRIPLES; i++) {
		const guint8 *triple;
		guint header;
		guint8 value;

		triple = data + LF_CLASS_QUESTIONNAIRE_HEADER + i * 3;
		if ((guint)triple[0] != warrior || (guint)triple[1] != rogue ||
		    (guint)triple[2] != mage)
			continue;
		header = i / 4;
		value = data[header];
		if (header > 3)
			value &= 0x0f;
		if (value >= LF_CLASS_FILE_CLASS_COUNT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "CLASSES.DAT: class byte %u is %u, beyond the %d classes",
			            header, (guint)value, LF_CLASS_FILE_CLASS_COUNT);
			return -1;
		}
		return (gint)value;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
	            "CLASSES.DAT has no result for %u warrior, %u rogue, %u mage answers",
	            warrior, rogue, mage);
	return -1;
}
