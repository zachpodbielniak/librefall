/*
 * lf-class-file.h - CLASS*.CFG / ENEMY*.CFG career records
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.1 (readers).  The record layout
 * and the decoding of its bitfields follow Daggerfall Unity's
 * DFCareer.cs and ClassFile.cs (MIT); see docs/formats/class.org and
 * docs/licenses.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CLASS_FILE_H
#define LF_CLASS_FILE_H

#include <gio/gio.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "vfs/lf-vfs.h"

G_BEGIN_DECLS

/**
 * LF_CAREER_RECORD_SIZE:
 *
 * Size in bytes of one career record: a CLASSnn.CFG file, or an
 * ENEMYnnn.CFG record of MONSTER.BSA.
 */
#define LF_CAREER_RECORD_SIZE (74)

/**
 * LF_CAREER_NAME_SIZE:
 *
 * Size of the NUL-padded name field of a career record.
 */
#define LF_CAREER_NAME_SIZE (16)

/**
 * LF_CLASS_FILE_CLASS_COUNT:
 *
 * Number of player classes: CLASS00.CFG (Mage) .. CLASS17.CFG (Knight)
 * plus CLASS18.CFG (the city watch's Knight).  Class n is enemy
 * #LfEnemy mobile id 128 + n.
 */
#define LF_CLASS_FILE_CLASS_COUNT (19)

/**
 * LfCareer:
 * @name: the career's name ("Spellsword", "Rat"); UTF-8, from the file
 * @advancement_multiplier: skill advancement multiplier (fixed point
 *   in the file, 0.3 .. 3.0)
 * @hit_points_per_level: classes: maximum hit points gained per level;
 *   monsters: the number of 1d8 hit point rolls
 * @attributes: base attributes, indexed by #LfAttribute
 * @primary_skills: primary skills (%LF_SKILL_NONE when empty)
 * @major_skills: major skills
 * @minor_skills: minor skills
 * @tolerances: tolerance of each #LfResistance
 * @proficiencies: proficiency with each #LfProficiencyGroup
 * @undead_attack_modifier: attitude towards undead
 * @daedra_attack_modifier: attitude towards daedra
 * @humanoid_attack_modifier: attitude towards humanoids
 * @animals_attack_modifier: attitude towards animals
 * @darkness_powered_magery: DFU `DarknessMageryFlags` bits
 * @light_powered_magery: DFU `LightMageryFlags` bits
 * @forbidden_materials: DFU `MaterialFlags` bits
 * @forbidden_shields: DFU `ShieldFlags` bits
 * @forbidden_armors: DFU `ArmorFlags` bits
 * @forbidden_proficiencies: `1 << LfProficiencyGroup` bits
 * @expert_proficiencies: `1 << LfProficiencyGroup` bits
 * @spell_point_multiplier: the classic multiplier code (DFU
 *   `SpellPointMultipliers`)
 * @spell_point_multiplier_value: the multiplier it stands for (0.5 .. 3.0)
 * @spell_absorption: DFU `SpellAbsorptionFlags` bits
 * @no_regen_spell_points: spell points do not regenerate
 * @acute_hearing: talent: acute hearing
 * @athleticism: talent: athleticism
 * @adrenaline_rush: talent: adrenaline rush
 * @regeneration: DFU `RegenerationFlags` bits
 * @rapid_healing: DFU `RapidHealingFlags` bits
 * @damage_from_sunlight: takes damage from sunlight
 * @damage_from_holy_places: takes damage in holy places
 * @raw: the undecoded record, for round trips and research
 *
 * One career: a player class (CLASSnn.CFG) or a monster's statistics
 * (ENEMYnnn.CFG inside MONSTER.BSA); Daggerfall Unity's `DFCareer`.
 * Reference counted; treat a career you did not create as read-only.
 */
typedef struct {
	gchar            *name;
	gdouble           advancement_multiplier;
	gint              hit_points_per_level;
	gint              attributes[8];
	LfSkill           primary_skills[3];
	LfSkill           major_skills[3];
	LfSkill           minor_skills[6];
	LfTolerance       tolerances[7];
	LfProficiency     proficiencies[6];
	LfAttackModifier  undead_attack_modifier;
	LfAttackModifier  daedra_attack_modifier;
	LfAttackModifier  humanoid_attack_modifier;
	LfAttackModifier  animals_attack_modifier;
	guint             darkness_powered_magery;
	guint             light_powered_magery;
	guint             forbidden_materials;
	guint             forbidden_shields;
	guint             forbidden_armors;
	guint             forbidden_proficiencies;
	guint             expert_proficiencies;
	gint              spell_point_multiplier;
	gdouble           spell_point_multiplier_value;
	guint             spell_absorption;
	gboolean          no_regen_spell_points;
	gboolean          acute_hearing;
	gboolean          athleticism;
	gboolean          adrenaline_rush;
	guint             regeneration;
	guint             rapid_healing;
	gboolean          damage_from_sunlight;
	gboolean          damage_from_holy_places;
	guint8            raw[74];

	/*< private >*/
	gint              ref_count;
} LfCareer;

GType lf_career_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CAREER (lf_career_get_type())

/**
 * lf_career_new:
 *
 * An empty career: no name, every attribute 50, no skills
 * (%LF_SKILL_NONE), every tolerance normal, multipliers 1.0.  Used by
 * tests and by scripts that build a custom class.
 *
 * Returns: (transfer full): a new career
 */
LfCareer *
lf_career_new(void);

/**
 * lf_career_new_from_data:
 * @data: (array length=length): a career record
 * @length: bytes in @data; must be at least %LF_CAREER_RECORD_SIZE
 * @error: return location for a #GError
 *
 * Decodes one record exactly as Daggerfall Unity's `ClassFile.Load` and
 * `DFCareer.StructureData`.  Only the first %LF_CAREER_RECORD_SIZE bytes
 * are read.  The record is rejected when it cannot be a career: a name
 * that is empty or holds control characters, a spell point multiplier
 * code that is not one of the six classic codes, or an advancement
 * multiplier outside 0.3 .. 3.0.
 *
 * Values the shipped data really contains are decoded the way Daggerfall
 * Unity resolves them, never "fixed": a tolerance flagged in several of
 * the four tolerance masks takes the first of resistant, immune, low
 * tolerance, critical weakness (ENEMY037.CFG has one); a proficiency both
 * forbidden and expert is forbidden; a skill byte outside 0 .. 34
 * (CLASS18.CFG and ENEMY005.CFG each have one) is %LF_SKILL_NONE.
 * @raw always keeps the original bytes.  The advancement multiplier is
 * rounded to two decimals as Daggerfall Unity does.
 *
 * Returns: (transfer full) (nullable): the career, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
LfCareer *
lf_career_new_from_data(
	const guint8  *data,
	gsize          length,
	GError       **error
);

/**
 * lf_career_ref:
 * @self: a career
 *
 * Returns: (transfer full): @self
 */
LfCareer *
lf_career_ref(LfCareer *self);

/**
 * lf_career_unref:
 * @self: (transfer full) (nullable): a career; %NULL is ignored (the
 *   class arrays of lf_class_file_load_classes() hold %NULL holes)
 */
void
lf_career_unref(LfCareer *self);

/**
 * lf_career_copy:
 * @self: a career
 *
 * Returns: (transfer full): a deep copy that can be modified
 */
LfCareer *
lf_career_copy(const LfCareer *self);

/**
 * lf_career_has_skill:
 * @self: a career
 * @skill: a skill
 *
 * Returns: %TRUE when @skill is one of the primary, major or minor skills
 */
gboolean
lf_career_has_skill(
	const LfCareer *self,
	LfSkill         skill
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfCareer, lf_career_unref)

#define LF_TYPE_CLASS_FILE (lf_class_file_get_type())

G_DECLARE_FINAL_TYPE(LfClassFile, lf_class_file, LF, CLASS_FILE, GObject)

/**
 * LfClassFile:
 *
 * One CLASSnn.CFG file: a single #LfCareer record (Daggerfall Unity's
 * `ClassFile`).  lf_class_file_load_classes() reads every class of an
 * ARENA2 directory at once.
 */

/**
 * lf_class_file_new_from_bytes:
 * @bytes: the file contents
 * @error: return location for a #GError
 *
 * A CLASSnn.CFG file is exactly one record: any other size fails.
 *
 * Returns: (transfer full) (nullable): the class file, or %NULL with
 *   %LF_ERROR_INVALID_DATA (wrong size, or a record
 *   lf_career_new_from_data() rejects)
 */
LfClassFile *
lf_class_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_class_file_new_from_file:
 * @path: path to a CLASSnn.CFG
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the class file, or %NULL with
 *   %LF_ERROR_IO or %LF_ERROR_INVALID_DATA
 */
LfClassFile *
lf_class_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_class_file_get_career:
 * @self: an #LfClassFile
 *
 * Returns: (transfer none): the career
 */
LfCareer *
lf_class_file_get_career(LfClassFile *self);

/**
 * lf_class_file_load_classes:
 * @vfs: the data directory
 * @error: return location for a #GError
 *
 * Reads CLASS00.CFG .. CLASS18.CFG (any case) from ARENA2.  Element n is
 * class n; a missing file leaves %NULL in its place, so the indices stay
 * the classic class numbers.  A file that exists but is malformed fails
 * the whole call.
 *
 * Returns: (transfer full) (element-type LfCareer) (nullable): the
 *   careers (%LF_CLASS_FILE_CLASS_COUNT elements), or %NULL with
 *   %LF_ERROR_NOT_FOUND when no class file exists, or
 *   %LF_ERROR_INVALID_DATA
 */
GPtrArray *
lf_class_file_load_classes(
	LfVfs   *vfs,
	GError **error
);

/**
 * lf_class_file_find_class:
 * @classes: (element-type LfCareer): careers from
 *   lf_class_file_load_classes() (elements may be %NULL)
 * @name: a class name, compared case-insensitively ("spellsword")
 *
 * Returns: the class number of @name, or -1
 */
gint
lf_class_file_find_class(
	GPtrArray   *classes,
	const gchar *name
);

/**
 * LF_CLASS_QUESTIONNAIRE_SIZE:
 *
 * Size of CLASSES.DAT, the result table of the character creation
 * questionnaire: 18 class bytes followed by 66 answer triples.
 */
#define LF_CLASS_QUESTIONNAIRE_SIZE (216)

/**
 * lf_class_file_questionnaire_class:
 * @classes_dat: the contents of CLASSES.DAT
 * @warrior: answers that counted for the warrior constellation
 * @rogue: answers that counted for the rogue constellation
 * @mage: answers that counted for the mage constellation
 * @error: return location for a #GError
 *
 * Maps the counts of the ten questionnaire answers to the class the
 * questionnaire suggests, as Daggerfall Unity's
 * `CreateCharClassQuestions` reads CLASSES.DAT: the first answer triple
 * equal to (@warrior, @rogue, @mage) selects class byte `index / 4` (the
 * high nibble of bytes 4 .. 17 is ignored, as FALL.EXE does).
 *
 * Returns: the class number (0 .. %LF_CLASS_FILE_CLASS_COUNT - 1), or -1
 *   with %LF_ERROR_NOT_FOUND (no triple matches; the three counts of a
 *   finished questionnaire add up to 10) or %LF_ERROR_INVALID_DATA (short
 *   file, or a class byte out of range)
 */
gint
lf_class_file_questionnaire_class(
	GBytes  *classes_dat,
	guint    warrior,
	guint    rogue,
	guint    mage,
	GError **error
);

G_END_DECLS

#endif /* LF_CLASS_FILE_H */
