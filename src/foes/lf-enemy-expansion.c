/*
 * lf-enemy-expansion.c - foes.expansion: an enemy pack's definitions,
 * sprites and encounter tables, read from the player's own install
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Enemy Expansion (and the packs built like it) ships its
 * enemies as data: CSV text assets for the new monsters and classes,
 * their careers, changes to classic monsters and classes and the random
 * encounter tables, beside custom sprite archives
 * (Textures/<archive>_<record>-<frame>.png).  The pack's C# code is not
 * run; the CSV columns are read here as the files themselves describe
 * them (column names, values), and land in Daggerfall Unity's own
 * extension points, ported: EnemyBasics.Enemies (lf_enemy_catalog_insert),
 * DaggerfallEntity.RegisterCustomCareerTemplate (the career passed with
 * it), IsClassEnemyId (lf_mobile_enemy_id_is_class) and the
 * RandomEncounters tables (lf_enemy_catalog_set_encounters).  Nothing of
 * the pack is committed: the files are the player's.
 *
 * See docs/entity/enemy-expansion.org.
 */

#include "librefall.h"
#include "entity/lf-entity-private.h"

#include <libregnum.h>
#include <string.h>

/* the number of entries of a classic encounter table */
#define ENCOUNTER_SLOTS (20)

/* the owner tag of an overlay pushed for the expansion */
#define OVERLAY_OWNER "enemy-expansion"

/* WeaponMaterialTypes member names after None (Iron = 0) */
static const gchar * const metal_names[] = {
	"Iron", "Steel", "Silver", "Elven", "Dwarven", "Mithril", "Adamantium", "Ebony",
	"Orcish", "Daedric", NULL
};

/* DFCareer tolerance columns of a career row, in LfResistance order */
static const struct {
	const gchar *column;
	LfResistance resistance;
} tolerance_columns[] = {
	{ "Paralysis", LF_RESISTANCE_PARALYSIS },
	{ "Magic", LF_RESISTANCE_MAGIC },
	{ "Poison", LF_RESISTANCE_POISON },
	{ "Fire", LF_RESISTANCE_FIRE },
	{ "Frost", LF_RESISTANCE_FROST },
	{ "Shock", LF_RESISTANCE_SHOCK }
};

/* career attribute columns, in LfAttribute order */
static const gchar * const attribute_columns[LF_ATTRIBUTE_COUNT] = {
	"Strength", "Intelligence", "Willpower", "Agility", "Endurance", "Personality", "Speed",
	"Luck"
};

/* ------------------------------------------------------------------ */
/* One CSV file                                                          */

/* a parsed CSV file: its header and rows (GStrv each) */
typedef struct {
	gchar     *path;    /* where it was read, for messages */
	GPtrArray *rows;    /* GStrv, the header first */
	guint      columns; /* fields of the header */
} Sheet;

static void
sheet_free(Sheet *sheet)
{
	if (sheet == NULL)
		return;
	g_free(sheet->path);
	if (sheet->rows != NULL)
		g_ptr_array_unref(sheet->rows);
	g_free(sheet);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC(Sheet, sheet_free)

/* reads @path; a broken file is logged and skipped (NULL) */
static Sheet *
sheet_read(const gchar *path)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	gsize length;
	Sheet *sheet;
	GPtrArray *rows;

	if (!g_file_get_contents(path, &text, &length, &error)) {
		g_warning("enemy expansion: %s: %s; the file is skipped", path, error->message);
		return NULL;
	}
	rows = lrg_csv_parse(text, (gssize)length, ',', &error);
	if (rows == NULL || rows->len == 0) {
		g_warning("enemy expansion: %s: %s; the file is skipped", path,
		          error != NULL ? error->message : "no header");
		if (rows != NULL)
			g_ptr_array_unref(rows);
		return NULL;
	}
	sheet = g_new0(Sheet, 1);
	sheet->path = g_strdup(path);
	sheet->rows = rows;
	sheet->columns = g_strv_length((gchar **)g_ptr_array_index(rows, 0));
	return sheet;
}

/* the column of @name in the header (any case), -1 when absent */
static gint
sheet_column(
	const Sheet *sheet,
	const gchar *name
){
	gchar **header;
	guint i;

	header = (gchar **)g_ptr_array_index(sheet->rows, 0);
	for (i = 0; header[i] != NULL; i++) {
		g_autofree gchar *trimmed = NULL;

		trimmed = g_strstrip(g_strdup(header[i]));
		if (g_ascii_strcasecmp(trimmed, name) == 0)
			return (gint)i;
	}
	return -1;
}

/* field @name of data row @row, trimmed; "" when the column is absent */
static const gchar *
sheet_field(
	const Sheet *sheet,
	guint        row,
	const gchar *name,
	gchar      **storage
){
	gchar **fields;
	gint column;
	guint n;

	g_clear_pointer(storage, g_free);
	column = sheet_column(sheet, name);
	fields = (gchar **)g_ptr_array_index(sheet->rows, row);
	n = g_strv_length(fields);
	if (column < 0 || (guint)column >= n)
		return "";
	*storage = g_strstrip(g_strdup(fields[column]));
	return *storage;
}

/* every copy of @relative on the overlays, bottom first, read */
static GPtrArray *
read_sheets(
	LfVfs       *vfs,
	const gchar *relative
){
	g_autoptr(GPtrArray) paths = NULL;
	GPtrArray *sheets;
	guint i;

	sheets = g_ptr_array_new_with_free_func((GDestroyNotify)sheet_free);
	if (relative == NULL)
		return sheets;
	paths = lf_vfs_find_override_all(vfs, relative, NULL);
	for (i = 0; i < paths->len; i++) {
		Sheet *sheet;

		sheet = sheet_read((const gchar *)g_ptr_array_index(paths, i));
		if (sheet != NULL)
			g_ptr_array_add(sheets, sheet);
	}
	return sheets;
}

/* ------------------------------------------------------------------ */
/* Field values                                                          */

/* an integer, or @fallback when empty or not a number */
static gint
value_int(
	const gchar *text,
	gint         fallback
){
	gchar *end;
	gint64 v;

	if (text == NULL || text[0] == '\0')
		return fallback;
	v = g_ascii_strtoll(text, &end, 10);
	if (end == text)
		return fallback;
	return (gint)CLAMP(v, (gint64)G_MININT, (gint64)G_MAXINT);
}

/* TRUE / FALSE as Unity's bool parsing spells them; empty is FALSE */
static gboolean
value_bool(const gchar *text)
{
	return text != NULL && (g_ascii_strcasecmp(text, "true") == 0 || strcmp(text, "1") == 0);
}

/* "KnightsAndMages" -> "knights-and-mages": the C# member name as our nick */
static gchar *
pascal_to_nick(const gchar *text)
{
	GString *out;
	const gchar *p;

	out = g_string_new(NULL);
	for (p = text; *p != '\0'; p++) {
		if (g_ascii_isupper(*p) && p != text)
			g_string_append_c(out, '-');
		if (*p == '_' || *p == ' ')
			continue;
		g_string_append_c(out, g_ascii_tolower(*p));
	}
	return g_string_free(out, FALSE);
}

/* the enum value of a C# member name, @fallback (logged) when unknown */
static gint
value_enum(
	GType        type,
	const gchar *text,
	gint         fallback,
	gint         id,
	const gchar *column
){
	g_autofree gchar *nick = NULL;
	gint value;

	if (text == NULL || text[0] == '\0')
		return fallback;
	nick = pascal_to_nick(text);
	if (lf_enum_from_nick(type, nick, &value))
		return value;
	g_debug("enemy expansion: id %d: %s \"%s\" is not one librefall knows; using the default",
	        id, column, text);
	return fallback;
}

/* "{ 0, 1, -1, 3 }" into @out (at most LF_MOBILE_ENEMY_MAX_FRAMES) */
static guint
value_frames(
	const gchar *text,
	gint        *out
){
	g_auto(GStrv) parts = NULL;
	g_autofree gchar *inner = NULL;
	guint n;
	guint i;

	if (text == NULL || text[0] == '\0')
		return 0;
	inner = g_strdup(text);
	g_strdelimit(inner, "{}[]", ' ');
	parts = g_strsplit(inner, ",", -1);
	n = 0;
	for (i = 0; parts[i] != NULL && n < LF_MOBILE_ENEMY_MAX_FRAMES; i++) {
		g_strstrip(parts[i]);
		if (parts[i][0] == '\0')
			continue;
		out[n++] = value_int(parts[i], 0);
	}
	return n;
}

/* a WeaponMaterialTypes name, -1 for none */
static gint
value_metal(const gchar *text)
{
	guint i;

	if (text == NULL || text[0] == '\0')
		return -1;
	for (i = 0; metal_names[i] != NULL; i++) {
		if (g_ascii_strcasecmp(text, metal_names[i]) == 0)
			return (gint)i;
	}
	return value_int(text, -1);
}

/*
 * value_glow:
 * A Unity colour "{r, g, b, a}".  Daggerfall Unity's glowing enemies
 * are `new Color(r, g, b) * scale` (EnemyBasics), alpha included, so
 * the alpha is the scale and r / a the 0 .. 255 component; packs write
 * the product.  0 for none.
 */
static guint32
value_glow(const gchar *text)
{
	g_auto(GStrv) parts = NULL;
	g_autofree gchar *inner = NULL;
	gdouble c[4];
	guint32 rgb[3];
	guint n;
	guint i;

	if (text == NULL || text[0] == '\0')
		return 0;
	inner = g_strdup(text);
	g_strdelimit(inner, "{}()", ' ');
	parts = g_strsplit(inner, ",", -1);
	for (n = 0; parts[n] != NULL && n < 4; n++)
		c[n] = g_ascii_strtod(g_strstrip(parts[n]), NULL);
	if (n < 3)
		return 0;
	if (n < 4 || c[3] <= 0.0 || c[3] > 1.0)
		c[3] = 1.0;
	for (i = 0; i < 3; i++) {
		gdouble v;

		v = c[i] / c[3];
		if (v <= 1.0)
			v *= 255.0;
		rgb[i] = (guint32)CLAMP(v + 0.5, 0.0, 255.0);
	}
	return rgb[0] << 24 | rgb[1] << 16 | rgb[2] << 8 | (guint32)(c[3] * 255.0 + 0.5);
}

/* the frame sequence of @key in the table, into @out */
static guint
table_frames(
	LfTables    *tables,
	const gchar *key,
	gint        *out
){
	g_autoptr(GVariant) node = NULL;
	guint count;

	node = lf_tables_lookup(tables, LF_ENEMY_EXPANSION_TABLE, key);
	if (node == NULL || !lf_entity_variant_get_int_array(node, out, LF_MOBILE_ENEMY_MAX_FRAMES, &count))
		return 0;
	return count;
}

/* ------------------------------------------------------------------ */
/* Sprites                                                               */

/*
 * archive_resolves:
 * Whether a sprite archive can be drawn: a TEXTURE file of the game
 * data, or a pack's `Textures/<archive>_0-0.png` (what Daggerfall Unity
 * imports a custom mobile archive from).
 */
static gboolean
archive_resolves(
	LfVfs *vfs,
	gint   archive
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *classic = NULL;
	g_autofree gchar *frame = NULL;

	if (archive <= 0)
		return FALSE;
	frame = lf_dfu_find_texture(vfs, (guint)archive, 0, 0, LF_DFU_TEXTURE_MAP_ALBEDO, NULL);
	if (frame != NULL)
		return TRUE;
	/* a private VFS without game data has no TEXTURE files to look at */
	if (lf_vfs_get_arena2_path(vfs)[0] == '\0')
		return FALSE;
	name = g_strdup_printf("TEXTURE.%03d", archive);
	classic = lf_vfs_find_arena2(vfs, name);
	return classic != NULL;
}

/* ------------------------------------------------------------------ */
/* Careers                                                               */

/* LfTolerance of a DFCareer.Tolerance member name */
static LfTolerance
value_tolerance(const gchar *text)
{
	if (text == NULL || text[0] == '\0' || g_ascii_strcasecmp(text, "Normal") == 0)
		return LF_TOLERANCE_NORMAL;
	if (g_ascii_strcasecmp(text, "Immune") == 0)
		return LF_TOLERANCE_IMMUNE;
	if (g_ascii_strcasecmp(text, "Resistant") == 0)
		return LF_TOLERANCE_RESISTANT;
	if (g_ascii_strcasecmp(text, "LowTolerance") == 0)
		return LF_TOLERANCE_LOW_TOLERANCE;
	if (g_ascii_strcasecmp(text, "CriticalWeakness") == 0)
		return LF_TOLERANCE_CRITICAL_WEAKNESS;
	return LF_TOLERANCE_NORMAL;
}

/* the careers by their Name column (later rows win) */
static GHashTable *
load_careers(GPtrArray *sheets)
{
	GHashTable *careers;
	guint s;

	careers = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)lf_career_unref);
	for (s = 0; s < sheets->len; s++) {
		Sheet *sheet;
		guint r;

		sheet = (Sheet *)g_ptr_array_index(sheets, s);
		for (r = 1; r < sheet->rows->len; r++) {
			g_autofree gchar *field = NULL;
			g_autofree gchar *name = NULL;
			LfCareer *career;
			const gchar *modifier;
			guint i;

			/* a copy: every sheet_field() call reuses @field */
			name = g_strdup(sheet_field(sheet, r, "Name", &field));
			if (name[0] == '\0')
				continue;
			career = lf_career_new();
			career->name = g_strdup(name);
			career->hit_points_per_level = value_int(sheet_field(sheet, r, "HitPointsPerLevel", &field), 8);
			for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
				career->attributes[i] = value_int(sheet_field(sheet, r, attribute_columns[i], &field), 50);
			for (i = 0; i < G_N_ELEMENTS(tolerance_columns); i++)
				career->tolerances[tolerance_columns[i].resistance] =
					value_tolerance(sheet_field(sheet, r, tolerance_columns[i].column, &field));
			modifier = sheet_field(sheet, r, "HumanoidAttackModifier", &field);
			if (g_ascii_strcasecmp(modifier, "Bonus") == 0)
				career->humanoid_attack_modifier = LF_ATTACK_MODIFIER_BONUS;
			else if (g_ascii_strcasecmp(modifier, "Phobia") == 0)
				career->humanoid_attack_modifier = LF_ATTACK_MODIFIER_PHOBIA;
			g_hash_table_replace(careers, g_ascii_strdown(name, -1), career);
		}
	}
	return careers;
}

/* a copy of the career @key named @name (the enemy's own name), or a
 * plain one when the pack has no such career */
static LfCareer *
career_for(
	GHashTable  *careers,
	const gchar *key,
	const gchar *name
){
	g_autofree gchar *lower = NULL;
	LfCareer *base;
	LfCareer *career;

	lower = g_ascii_strdown(key != NULL ? key : "", -1);
	base = (LfCareer *)g_hash_table_lookup(careers, lower);
	career = base != NULL ? lf_career_copy(base) : lf_career_new();
	g_free(career->name);
	career->name = g_strdup(name);
	return career;
}

/* ------------------------------------------------------------------ */
/* Enemies                                                               */

/* the fields both new monsters and new classes have */
static void
read_common(
	const Sheet   *sheet,
	guint          r,
	LfMobileEnemy *def,
	LfTables      *tables
){
	g_autofree gchar *field = NULL;
	gint frames[LF_MOBILE_ENEMY_MAX_FRAMES];
	const gchar *text;
	gboolean no_spell_anims;
	guint n;
	guint v;

	def->behaviour = (LfMobileBehaviour)value_enum(LF_TYPE_MOBILE_BEHAVIOUR,
		sheet_field(sheet, r, "Behaviour", &field), def->behaviour, def->id, "Behaviour");
	def->affinity = (LfMobileAffinity)value_enum(LF_TYPE_MOBILE_AFFINITY,
		sheet_field(sheet, r, "Affinity", &field), def->affinity, def->id, "Affinity");
	def->team = (LfMobileTeam)value_enum(LF_TYPE_MOBILE_TEAM,
		sheet_field(sheet, r, "Team", &field), def->team, def->id, "Team");
	def->male_texture = value_int(sheet_field(sheet, r, "MaleTexture", &field), def->male_texture);
	def->female_texture = value_int(sheet_field(sheet, r, "FemaleTexture", &field), def->male_texture);
	def->corpse_texture_archive = value_int(sheet_field(sheet, r, "CorpseTextureArchive", &field),
	                                        def->corpse_texture_archive);
	def->corpse_texture_record = value_int(sheet_field(sheet, r, "CorpseTextureRecord", &field),
	                                       def->corpse_texture_record);
	def->female_corpse_texture_archive = value_int(sheet_field(sheet, r, "FemaleCorpseTextureArchive",
	                                                           &field), 0);
	def->female_corpse_texture_record = value_int(sheet_field(sheet, r, "FemaleCorpseTextureRecord",
	                                                          &field), 0);
	def->has_idle = value_bool(sheet_field(sheet, r, "HasIdle", &field));
	def->casts_spells = value_bool(sheet_field(sheet, r, "CastsMagic", &field));
	def->can_open_doors = value_bool(sheet_field(sheet, r, "CanOpenDoors", &field));
	def->parry_sounds = value_bool(sheet_field(sheet, r, "ParrySounds", &field));
	def->sees_through_invisibility = value_bool(sheet_field(sheet, r, "SeesThroughInvisibility",
	                                                        &field));
	def->no_shadow = value_bool(sheet_field(sheet, r, "NoShadow", &field));
	def->min_metal_to_hit = value_metal(sheet_field(sheet, r, "MinMetalToHit", &field));
	text = sheet_field(sheet, r, "LootTableKey", &field);
	if (text[0] != '\0') {
		g_free(def->loot_table_key);
		def->loot_table_key = g_strdup(text);
	}
	def->glow_color = value_glow(sheet_field(sheet, r, "GlowColor", &field));
	def->gender = LF_MOBILE_GENDER_UNSPECIFIED;
	text = sheet_field(sheet, r, "ForcedGender", &field);
	if (g_ascii_strcasecmp(text, "Male") == 0)
		def->gender = LF_MOBILE_GENDER_MALE;
	else if (g_ascii_strcasecmp(text, "Female") == 0)
		def->gender = LF_MOBILE_GENDER_FEMALE;

	/* --- the attack sequences: PrimaryAttackAnimFrames, 2 and 3 --- */
	memset(def->n_attack_frames, 0, sizeof(def->n_attack_frames));
	memset(def->attack_chances, 0, sizeof(def->attack_chances));
	for (v = 0; v < 3; v++) {
		g_autofree gchar *column = NULL;
		g_autofree gchar *chance = NULL;

		column = v == 0 ? g_strdup("PrimaryAttackAnimFrames")
		                : g_strdup_printf("PrimaryAttackAnimFrames%u", v + 1);
		n = value_frames(sheet_field(sheet, r, column, &field), frames);
		memcpy(&def->attack_frames[v * LF_MOBILE_ENEMY_MAX_FRAMES], frames, n * sizeof(gint));
		def->n_attack_frames[v] = n;
		if (v > 0) {
			chance = g_strdup_printf("ChanceForAttack%u", v + 1);
			def->attack_chances[v] = n > 0 ? value_int(sheet_field(sheet, r, chance, &field), 0) : 0;
		}
	}

	/*
	 * --- ranged attacks and spells: records 20 .. 24 are the bow or the
	 * spell, 25 .. 29 the spell of one that has both; an enemy that
	 * casts without its own spell records (NoSpellAnims) casts with its
	 * attack (DFU MobileStates.Spell without HasSpellAnimation)
	 */
	def->has_ranged_attack1 = value_bool(sheet_field(sheet, r, "HasRangedAttack", &field));
	def->has_ranged_combat = def->has_ranged_attack1;
	def->has_ranged_attack2 = def->has_ranged_attack1 && def->casts_spells;
	def->prefers_ranged = FALSE;
	def->n_ranged_attack_frames = 0;
	if (def->has_ranged_attack1)
		def->n_ranged_attack_frames = table_frames(tables, "ranged-attack-frames",
		                                           def->ranged_attack_frames);
	no_spell_anims = value_bool(sheet_field(sheet, r, "NoSpellAnims", &field));
	def->has_spell_animation = def->casts_spells && !no_spell_anims;
	def->n_spell_frames = 0;
	if (def->has_spell_animation)
		def->n_spell_frames = table_frames(tables, "spell-frames", def->spell_frames);
	def->has_seducer_transform1 = FALSE;
	def->has_seducer_transform2 = FALSE;
}

/* a new monster of a MonsterBase row (ids whose bit 7 is clear) */
static void
read_monster(
	const Sheet   *sheet,
	guint          r,
	LfMobileEnemy *def,
	LfTables      *tables
){
	g_autofree gchar *field = NULL;

	def->level = value_int(sheet_field(sheet, r, "Level", &field), 1);
	def->min_damage = value_int(sheet_field(sheet, r, "MinDamage", &field), 1);
	def->max_damage = value_int(sheet_field(sheet, r, "MaxDamage", &field), def->min_damage);
	def->min_damage2 = value_int(sheet_field(sheet, r, "MinDamage2", &field), 0);
	def->max_damage2 = value_int(sheet_field(sheet, r, "MaxDamage2", &field), 0);
	def->min_damage3 = value_int(sheet_field(sheet, r, "MinDamage3", &field), 0);
	def->max_damage3 = value_int(sheet_field(sheet, r, "MaxDamage3", &field), 0);
	def->min_health = value_int(sheet_field(sheet, r, "MinHealth", &field), 1);
	def->max_health = value_int(sheet_field(sheet, r, "MaxHealth", &field), def->min_health);
	def->armor_value = value_int(sheet_field(sheet, r, "ArmorValue", &field), 0);
	def->weight = value_int(sheet_field(sheet, r, "Weight", &field), 0);
	def->move_sound = value_int(sheet_field(sheet, r, "MoveSound", &field), -1);
	def->bark_sound = value_int(sheet_field(sheet, r, "BarkSound", &field), -1);
	def->attack_sound = value_int(sheet_field(sheet, r, "AttackSound", &field), -1);
	read_common(sheet, r, def, tables);
}

/* a new class of a ClassBase row (ids whose bit 7 is set) */
static void
read_class(
	const Sheet   *sheet,
	guint          r,
	LfMobileEnemy *def,
	LfTables      *tables
){
	def->affinity = LF_MOBILE_AFFINITY_HUMAN;
	read_common(sheet, r, def, tables);
}

/* a blank definition: no textures, no sounds (-1), no metal limit */
static LfMobileEnemy *
blank_definition(gint id)
{
	LfMobileEnemy *def;

	def = g_new0(LfMobileEnemy, 1);
	def->id = id;
	def->move_sound = -1;
	def->bark_sound = -1;
	def->attack_sound = -1;
	def->min_metal_to_hit = -1;
	def->loot_table_key = g_strdup("");
	return def;
}

/* the definition a new enemy starts from: the class template for a
 * class (its blood, weight and sounds), else a blank monster */
static LfMobileEnemy *
start_definition(
	LfEnemyCatalog *catalog,
	LfTables       *tables,
	gint            id
){
	const LfMobileEnemy *template;
	LfMobileEnemy *def;
	gint64 template_id;

	if (lf_mobile_enemy_id_is_class(id) &&
	    lf_tables_lookup_int(tables, LF_ENEMY_EXPANSION_TABLE, "class-template", &template_id) &&
	    (template = lf_enemy_catalog_lookup(catalog, (gint)template_id)) != NULL) {
		def = lf_mobile_enemy_copy(template);
		def->id = id;
		return def;
	}
	return blank_definition(id);
}

/* counts of what one preparation did, for the summary line */
typedef struct {
	guint added;
	guint changed;
	guint skipped;
	guint tables;
} Counts;

/* adds every row of @sheets (monsters, or classes when @classes) */
static void
add_new_enemies(
	LfEnemyCatalog *catalog,
	LfTables       *tables,
	LfVfs          *vfs,
	GPtrArray      *sheets,
	GHashTable     *careers,
	gboolean        classes,
	GHashTable     *skipped,
	Counts         *counts
){
	guint s;

	for (s = 0; s < sheets->len; s++) {
		Sheet *sheet;
		guint r;

		sheet = (Sheet *)g_ptr_array_index(sheets, s);
		for (r = 1; r < sheet->rows->len; r++) {
			g_autoptr(LfMobileEnemy) def = NULL;
			g_autoptr(LfCareer) career = NULL;
			g_autofree gchar *field = NULL;
			g_autofree gchar *name = NULL;
			const gchar *text;
			gint id;

			id = value_int(sheet_field(sheet, r, "ID", &field), -1);
			if (id < 0)
				continue;
			if (lf_mobile_enemy_id_is_class(id) != classes) {
				g_message("enemy expansion: %s: id %d is a %s id in the %s file; it is left out",
				          sheet->path, id, classes ? "monster" : "class",
				          classes ? "class" : "monster");
				continue;
			}
			name = g_strdup(sheet_field(sheet, r, "Name", &field));
			def = start_definition(catalog, tables, id);
			if (classes)
				read_class(sheet, r, def, tables);
			else
				read_monster(sheet, r, def, tables);

			/* --- the sprites: no archive, no enemy (the rest goes on) --- */
			if (!archive_resolves(vfs, def->male_texture)) {
				g_message("enemy expansion: %s (id %d) has no sprites: neither TEXTURE.%03d nor "
				          "Textures/%d_0-0.png; it is left out", name, id, def->male_texture,
				          def->male_texture);
				g_hash_table_add(skipped, GINT_TO_POINTER(id));
				counts->skipped++;
				continue;
			}
			if (!archive_resolves(vfs, def->female_texture)) {
				g_debug("enemy expansion: %s (id %d): female archive %d missing, drawn as male",
				        name, id, def->female_texture);
				def->female_texture = def->male_texture;
			}
			text = sheet_field(sheet, r, "Career", &field);
			career = career_for(careers, text[0] != '\0' ? text : name, name);
			lf_enemy_catalog_insert(catalog, def, career);
			g_hash_table_remove(skipped, GINT_TO_POINTER(id));
			counts->added++;
		}
	}
}

/* ClassicMonsterReplacement / ClassicClassBase: changes to classic ids */
static void
change_classic(
	LfEnemyCatalog *catalog,
	LfVfs          *vfs,
	GPtrArray      *sheets,
	Counts         *counts
){
	static const struct {
		const gchar *column;
		gsize        offset;
	} ints[] = {
		{ "Level", G_STRUCT_OFFSET(LfMobileEnemy, level) },
		{ "MinDamage", G_STRUCT_OFFSET(LfMobileEnemy, min_damage) },
		{ "MaxDamage", G_STRUCT_OFFSET(LfMobileEnemy, max_damage) },
		{ "MinDamage2", G_STRUCT_OFFSET(LfMobileEnemy, min_damage2) },
		{ "MaxDamage2", G_STRUCT_OFFSET(LfMobileEnemy, max_damage2) },
		{ "MinDamage3", G_STRUCT_OFFSET(LfMobileEnemy, min_damage3) },
		{ "MaxDamage3", G_STRUCT_OFFSET(LfMobileEnemy, max_damage3) },
		{ "ArmorValue", G_STRUCT_OFFSET(LfMobileEnemy, armor_value) },
		{ "MinHealth", G_STRUCT_OFFSET(LfMobileEnemy, min_health) },
		{ "MaxHealth", G_STRUCT_OFFSET(LfMobileEnemy, max_health) }
	};
	guint s;

	for (s = 0; s < sheets->len; s++) {
		Sheet *sheet;
		guint r;

		sheet = (Sheet *)g_ptr_array_index(sheets, s);
		for (r = 1; r < sheet->rows->len; r++) {
			g_autoptr(LfMobileEnemy) def = NULL;
			g_autofree gchar *field = NULL;
			const LfMobileEnemy *classic;
			gint id;
			gint archive;
			guint i;

			id = value_int(sheet_field(sheet, r, "ID", &field), -1);
			classic = lf_enemy_catalog_lookup(catalog, id);
			if (classic == NULL) {
				g_debug("enemy expansion: %s changes id %d, which the catalog does not have",
				        sheet->path, id);
				continue;
			}
			def = lf_mobile_enemy_copy(classic);

			/* an empty cell keeps the classic value */
			for (i = 0; i < G_N_ELEMENTS(ints); i++) {
				gint *slot;

				slot = (gint *)G_STRUCT_MEMBER_P(def, ints[i].offset);
				*slot = value_int(sheet_field(sheet, r, ints[i].column, &field), *slot);
			}
			def->team = (LfMobileTeam)value_enum(LF_TYPE_MOBILE_TEAM, sheet_field(sheet, r, "Team", &field),
			                                     def->team, id, "Team");

			/* a new sprite set only when it can be drawn */
			archive = value_int(sheet_field(sheet, r, "MaleTexture", &field), def->male_texture);
			if (archive != def->male_texture && archive_resolves(vfs, archive))
				def->male_texture = archive;
			else if (archive != def->male_texture)
				g_message("enemy expansion: id %d keeps its sprites: archive %d has none", id, archive);
			archive = value_int(sheet_field(sheet, r, "FemaleTexture", &field), def->female_texture);
			if (archive != def->female_texture && archive_resolves(vfs, archive))
				def->female_texture = archive;
			if (def->max_health < def->min_health)
				def->max_health = def->min_health;
			lf_enemy_catalog_insert(catalog, def, NULL);
			counts->changed++;
		}
	}
}

/* DefaultTableReplacement: the 20 entries of the tables a row names */
static void
replace_encounters(
	LfEnemyCatalog *catalog,
	GPtrArray      *sheets,
	Counts         *counts
){
	guint s;

	for (s = 0; s < sheets->len; s++) {
		Sheet *sheet;
		guint r;

		sheet = (Sheet *)g_ptr_array_index(sheets, s);
		for (r = 1; r < sheet->rows->len; r++) {
			g_autofree gchar *field = NULL;
			g_auto(GStrv) indices = NULL;
			gint ids[ENCOUNTER_SLOTS];
			guint n;
			guint t;

			/* --- the entries; an id the catalog lacks keeps the slot --- */
			for (n = 0; n < ENCOUNTER_SLOTS; n++) {
				g_autofree gchar *column = NULL;

				column = g_strdup_printf("%u", n + 1);
				ids[n] = value_int(sheet_field(sheet, r, column, &field), -1);
			}

			/* --- "Table Indices": one or more table numbers --- */
			indices = g_strsplit_set(sheet_field(sheet, r, "Table Indices", &field), " ;|", -1);
			for (t = 0; indices[t] != NULL; t++) {
				const gint *classic;
				gint merged[ENCOUNTER_SLOTS];
				guint length;
				gint table;

				table = value_int(indices[t], -1);
				if (table < 0)
					continue;
				classic = lf_enemy_catalog_get_encounters(catalog, (guint)table, &length);
				if (classic == NULL || length == 0) {
					g_debug("enemy expansion: no encounter table %d to replace", table);
					continue;
				}
				for (n = 0; n < ENCOUNTER_SLOTS; n++) {
					merged[n] = ids[n];
					if (merged[n] < 0 || lf_enemy_catalog_lookup(catalog, merged[n]) == NULL)
						merged[n] = classic[MIN(n, length - 1)];
				}
				if (lf_enemy_catalog_set_encounters(catalog, (guint)table, merged, ENCOUNTER_SLOTS))
					counts->tables++;
			}
		}
	}
}

/* ------------------------------------------------------------------ */
/* Finding the pack                                                      */

static gboolean
require_directory(
	const gchar  *label,
	const gchar  *path,
	gchar       **out_expanded,
	GError      **error
){
	g_autofree gchar *expanded = NULL;
	GDir *dir;
	GError *local;

	expanded = lf_fs_expand_user_path(path);
	local = NULL;
	dir = g_dir_open(expanded, 0, &local);
	if (dir == NULL) {
		if (!g_file_test(expanded, G_FILE_TEST_EXISTS))
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: %s does not exist", label, expanded);
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: %s is not a directory", label, expanded);
		g_clear_error(&local);
		return FALSE;
	}
	g_dir_close(dir);
	if (out_expanded != NULL)
		*out_expanded = g_steal_pointer(&expanded);
	return TRUE;
}

/*
 * mount_pack:
 * The installed enemy-expansion pack on @vfs, unless its definitions are
 * already there (the bundle loader mounts every installed pack's .dfmod
 * files): its .dfmod bundles, else a loose copy (the files
 * `lf-dump dfmod --out` writes) by the parent of its Text directory.
 */
static void
mount_pack(
	LfConfig    *config,
	LfVfs       *vfs,
	const gchar *monsters_file
){
	g_autoptr(LfAssetStore) store = NULL;
	g_autoptr(LfAssetManifest) manifest = NULL;
	g_auto(GStrv) bundles = NULL;
	g_auto(GStrv) texts = NULL;
	guint i;

	if (monsters_file != NULL) {
		g_autofree gchar *mounted = NULL;

		mounted = lf_vfs_find_override(vfs, monsters_file, NULL);
		if (mounted != NULL)
			return;
	}
	store = lf_asset_store_new_for_config(config);
	manifest = lf_asset_store_get_manifest(store, LF_ENEMY_EXPANSION_ASSET_PACK);
	if (manifest == NULL)
		return;
	bundles = lf_asset_store_find_dirs_with_suffix(store, LF_ENEMY_EXPANSION_ASSET_PACK, ".dfmod");
	for (i = 0; bundles[i] != NULL; i++) {
		GDir *handle;
		const gchar *entry;

		handle = g_dir_open(bundles[i], 0, NULL);
		if (handle == NULL)
			continue;
		while ((entry = g_dir_read_name(handle)) != NULL) {
			g_autoptr(GError) error = NULL;
			g_autoptr(LfDfmod) mod = NULL;
			g_autofree gchar *path = NULL;
			g_autofree gchar *owner = NULL;
			gsize length;

			length = strlen(entry);
			if (length <= 6 || g_ascii_strcasecmp(entry + length - 6, ".dfmod") != 0)
				continue;
			path = g_build_filename(bundles[i], entry, NULL);
			mod = lf_dfmod_new_from_file(path, &error);
			if (mod == NULL) {
				g_warning("enemy expansion: %s: %s", path, error->message);
				continue;
			}
			owner = g_strconcat(LF_DFMOD_OWNER_PREFIX, lf_dfmod_get_name(mod), NULL);
			lf_vfs_add_source(vfs, LF_VFS_SOURCE(mod), owner);
		}
		g_dir_close(handle);
	}
	if (bundles[0] != NULL)
		return;

	/* a loose pack: Text/ and Textures/ under one directory */
	texts = lf_asset_store_find_dirs_named(store, LF_ENEMY_EXPANSION_ASSET_PACK, "Text");
	if (texts[0] != NULL) {
		g_autofree gchar *root = NULL;

		root = g_path_get_dirname(texts[0]);
		lf_vfs_add_overlay(vfs, root, OVERLAY_OWNER);
	}
}

/* ------------------------------------------------------------------ */
/* Public                                                               */

guint
lf_enemy_expansion_load(
	LfEnemyCatalog *catalog,
	LfVfs          *vfs,
	LfTables       *tables
){
	g_autoptr(GPtrArray) monsters = NULL;
	g_autoptr(GPtrArray) classes = NULL;
	g_autoptr(GPtrArray) career_sheets = NULL;
	g_autoptr(GPtrArray) monster_changes = NULL;
	g_autoptr(GPtrArray) class_changes = NULL;
	g_autoptr(GPtrArray) encounters = NULL;
	g_autoptr(GHashTable) careers = NULL;
	g_autoptr(GHashTable) skipped = NULL;
	g_autofree gchar *monsters_file = NULL;
	g_autofree gchar *classes_file = NULL;
	g_autofree gchar *careers_file = NULL;
	g_autofree gchar *monster_changes_file = NULL;
	g_autofree gchar *class_changes_file = NULL;
	g_autofree gchar *encounters_file = NULL;
	Counts counts;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(catalog), 0);
	g_return_val_if_fail(LF_IS_VFS(vfs), 0);
	g_return_val_if_fail(LF_IS_TABLES(tables), 0);

	memset(&counts, 0, sizeof(counts));
	monsters_file = lf_tables_lookup_string(tables, LF_ENEMY_EXPANSION_TABLE, "files/monsters");
	classes_file = lf_tables_lookup_string(tables, LF_ENEMY_EXPANSION_TABLE, "files/classes");
	careers_file = lf_tables_lookup_string(tables, LF_ENEMY_EXPANSION_TABLE, "files/careers");
	monster_changes_file = lf_tables_lookup_string(tables, LF_ENEMY_EXPANSION_TABLE,
	                                               "files/monster-changes");
	class_changes_file = lf_tables_lookup_string(tables, LF_ENEMY_EXPANSION_TABLE, "files/class-changes");
	encounters_file = lf_tables_lookup_string(tables, LF_ENEMY_EXPANSION_TABLE, "files/encounters");

	monsters = read_sheets(vfs, monsters_file);
	classes = read_sheets(vfs, classes_file);
	career_sheets = read_sheets(vfs, careers_file);
	monster_changes = read_sheets(vfs, monster_changes_file);
	class_changes = read_sheets(vfs, class_changes_file);
	encounters = read_sheets(vfs, encounters_file);

	/* --- careers, new enemies, changed classics, then the tables that
	 * name them (an entry left out keeps the classic slot) --- */
	careers = load_careers(career_sheets);
	skipped = g_hash_table_new(g_direct_hash, g_direct_equal);
	add_new_enemies(catalog, tables, vfs, monsters, careers, FALSE, skipped, &counts);
	add_new_enemies(catalog, tables, vfs, classes, careers, TRUE, skipped, &counts);
	change_classic(catalog, vfs, monster_changes, &counts);
	change_classic(catalog, vfs, class_changes, &counts);
	replace_encounters(catalog, encounters, &counts);

	if (counts.added + counts.changed + counts.tables + counts.skipped > 0)
		g_message("enemy expansion: %u new enemies, %u classic enemies changed, %u encounter "
		          "tables replaced, %u left out without sprites", counts.added, counts.changed,
		          counts.tables, counts.skipped);
	return counts.added;
}

gboolean
lf_enemy_expansion_prepare(
	LfConfig        *config,
	LfVfs           *vfs,
	LfTables        *tables,
	LfEnemyCatalog **catalog,
	GError         **error
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *expanded = NULL;
	g_autoptr(LfVfs) local = NULL;
	gboolean on;
	guint added;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);
	g_return_val_if_fail(catalog != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	on = FALSE;
	g_object_get(config, "foes-expansion", &on, "foes-expansion-path", &path, NULL);
	if (!on)
		return TRUE;
	if (path != NULL && path[0] != '\0' &&
	    !require_directory("foes.expansion-path", path, &expanded, error))
		return FALSE;
	if (*catalog == NULL) {
		if (!LF_IS_TABLES(tables)) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "foes.expansion: no enemy tables");
			return FALSE;
		}
		*catalog = lf_enemy_catalog_new(tables, NULL, NULL, error);
		if (*catalog == NULL)
			return FALSE;
	}

	/* --- where the pack is: the set path (a Daggerfall Unity layout,
	 * pushed on top so its sprites draw too), else the installed pack --- */
	if (vfs == NULL)
		vfs = local = lf_vfs_new("");
	if (expanded != NULL) {
		lf_vfs_add_overlay(vfs, expanded, OVERLAY_OWNER);
	} else {
		g_autofree gchar *monsters_file = NULL;

		monsters_file = lf_tables_lookup_string(tables, LF_ENEMY_EXPANSION_TABLE, "files/monsters");
		mount_pack(config, vfs, monsters_file);
	}

	added = lf_enemy_expansion_load(*catalog, vfs, tables);
	if (added == 0)
		g_warning("enemy expansion: foes.expansion is on with no enemy pack at foes.expansion-path, "
		          "in the enemy-expansion asset pack or in a mounted bundle; new enemy ids will not "
		          "spawn (librefall --fetch-assets enemy-expansion)");
	return TRUE;
}

gint
lf_enemy_expansion_newcomer_id(LfTables *tables)
{
	gint64 id;

	if (!LF_IS_TABLES(tables) ||
	    !lf_tables_lookup_int(tables, LF_ENEMY_EXPANSION_TABLE, "farm-raid-newcomer", &id))
		return -1;
	return (gint)id;
}
