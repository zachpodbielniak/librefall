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
 * The pack's own C# is public (the Daggerfall Bestiary Project on
 * GitHub) but carries no licence: it was read as a behaviour reference
 * only (how its encounter tables are picked, what its troll corpse is,
 * when EquipmentTable applies, its attack chance defaults, its quest
 * foes) and nothing of it is copied; this file is librefall's own.
 *
 * See docs/entity/enemy-expansion.org.
 */

#include "librefall.h"
#include "entity/lf-entity-private.h"
#include "combat/lf-casting-private.h"

#include <json-glib/json-glib.h>
#include <libregnum.h>
#include <string.h>

/* the number of entries of a classic encounter table */
#define ENCOUNTER_SLOTS (20)

/* the owner tag of an overlay pushed for the expansion */
#define OVERLAY_OWNER "enemy-expansion"

/* the catalog data holding what one load applied (column report) */
#define REPORT_KEY "lf-enemy-expansion-report"

/* the catalog data holding the new enemies' quest foe rows (id -> row) */
#define QUEST_FOES_KEY "lf-enemy-expansion-quest-foes"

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

/* ------------------------------------------------------------------ */
/* The column report                                                     */

/* how many rows set a column, and how many of those were applied */
typedef struct {
	guint set;
	guint applied;
} ColumnCount;

/* the report of @catalog's last load, made when missing */
static GHashTable *
report_of(LfEnemyCatalog *catalog)
{
	GHashTable *report;

	report = (GHashTable *)g_object_get_data(G_OBJECT(catalog), REPORT_KEY);
	if (report == NULL) {
		report = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
		g_object_set_data_full(G_OBJECT(catalog), REPORT_KEY, report,
		                       (GDestroyNotify)g_hash_table_unref);
	}
	return report;
}

/* one row set @column; @applied when librefall does what it says */
static void
report_column(
	GHashTable  *report,
	const gchar *column,
	gboolean     applied
){
	ColumnCount *count;

	if (report == NULL)
		return;
	count = (ColumnCount *)g_hash_table_lookup(report, column);
	if (count == NULL) {
		count = g_new0(ColumnCount, 1);
		g_hash_table_insert(report, g_strdup(column), count);
	}
	count->set++;
	if (applied)
		count->applied++;
}

/* the int value of @name in the table map @map, any case; FALSE when absent */
static gboolean
table_map_int(
	LfTables    *tables,
	const gchar *map,
	const gchar *name,
	gint        *out
){
	g_autoptr(GVariant) dict = NULL;
	GVariantIter iter;
	const gchar *key;
	GVariant *value;

	dict = lf_tables_lookup(tables, LF_ENEMY_EXPANSION_TABLE, map);
	if (dict == NULL || !g_variant_is_of_type(dict, G_VARIANT_TYPE_VARDICT))
		return FALSE;
	g_variant_iter_init(&iter, dict);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		gboolean match;

		match = g_ascii_strcasecmp(key, name) == 0 && g_variant_is_of_type(value, G_VARIANT_TYPE_INT64);
		if (match)
			*out = (gint)g_variant_get_int64(value);
		g_variant_unref(value);
		if (match)
			return TRUE;
	}
	return FALSE;
}

/* whether the table's on-hit list has @code */
static gboolean
on_hit_known(
	LfTables *tables,
	gint      code
){
	g_autoptr(GVariant) rows = NULL;
	gsize i;

	rows = lf_tables_lookup(tables, LF_ENEMY_EXPANSION_TABLE, "on-hit");
	if (rows == NULL || !g_variant_is_of_type(rows, G_VARIANT_TYPE("av")))
		return FALSE;
	for (i = 0; i < g_variant_n_children(rows); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) row = NULL;
		gint64 value;

		boxed = g_variant_get_child_value(rows, i);
		row = g_variant_get_variant(boxed);
		if (g_variant_is_of_type(row, G_VARIANT_TYPE_VARDICT) &&
		    g_variant_lookup(row, "code", "x", &value) && value == code)
			return TRUE;
	}
	return FALSE;
}

/*
 * read_spellbook:
 * A Spellbook cell: spell ids ("7,10,29,44"; SPELLS.STD and the mods'
 * SpellRecords.json), the name of a classic monster's list ("FireDaedra",
 * the table's spellbook-tables) or "Class" (the class sets by level).
 * Returns FALSE when a part names nothing librefall knows (logged; the
 * parts it knows are kept).
 */
static gboolean
read_spellbook(
	const gchar   *text,
	LfMobileEnemy *def,
	LfTables      *tables
){
	g_auto(GStrv) parts = NULL;
	gboolean known;
	guint i;

	def->has_spellbook = FALSE;
	def->spellbook_class = FALSE;
	def->n_spellbook = 0;
	known = TRUE;
	parts = g_strsplit_set(text, ",; ", -1);
	for (i = 0; parts[i] != NULL; i++) {
		gchar *end;
		gint64 id;
		gint mobile;

		if (parts[i][0] == '\0')
			continue;
		id = g_ascii_strtoll(parts[i], &end, 10);
		if (end != parts[i] && *end == '\0' && id >= 0 && id <= G_MAXINT) {
			if (def->n_spellbook < LF_MOBILE_ENEMY_MAX_SPELLS)
				def->spellbook[def->n_spellbook++] = (gint)id;
			def->has_spellbook = TRUE;
		} else if (g_ascii_strcasecmp(parts[i], "Class") == 0) {
			def->spellbook_class = TRUE;
			def->has_spellbook = TRUE;
		} else if (table_map_int(tables, "spellbook-tables", parts[i], &mobile)) {
			g_autoptr(GArray) list = NULL;
			guint k;

			list = lf_enemy_spells_get_list(mobile, 0, FALSE);
			for (k = 0; k < list->len && def->n_spellbook < LF_MOBILE_ENEMY_MAX_SPELLS; k++)
				def->spellbook[def->n_spellbook++] = g_array_index(list, gint, k);
			def->has_spellbook = TRUE;
		} else {
			g_message("enemy expansion: id %d: Spellbook \"%s\" names no spell list librefall "
			          "knows; it is skipped", def->id, parts[i]);
			known = FALSE;
		}
	}
	return known;
}

/*
 * read_extras:
 * The columns past the classic MobileEnemy fields (docs/entity/
 * enemy-expansion.org, "Columns"): Group, Language, Spellbook, OnHit,
 * NoBlood, EquipmentTable.  A file that has the column decides for its
 * rows (an empty Group or Language is none); one without it keeps the
 * classic rule.  Each set cell is counted in @report, applied or not.
 */
static void
read_extras(
	const Sheet   *sheet,
	guint          r,
	LfMobileEnemy *def,
	LfTables      *tables,
	GHashTable    *report
){
	g_autofree gchar *field = NULL;
	const gchar *text;
	gint value;

	/* --- Group: DFCareer.EnemyGroups --- */
	if (sheet_column(sheet, "Group") >= 0) {
		text = sheet_field(sheet, r, "Group", &field);
		def->has_enemy_group = TRUE;
		def->enemy_group = LF_ENEMY_GROUP_NONE;
		if (text[0] != '\0') {
			g_autofree gchar *nick = NULL;

			nick = pascal_to_nick(text);
			if (lf_enum_from_nick(LF_TYPE_ENEMY_GROUP, nick, &value)) {
				def->enemy_group = value;
				report_column(report, "Group", TRUE);
			} else {
				g_message("enemy expansion: id %d: Group \"%s\" is not one librefall knows; none",
				          def->id, text);
				report_column(report, "Group", FALSE);
			}
		}
	}

	/* --- Language: the DFCareer.Skills member that pacifies it --- */
	if (sheet_column(sheet, "Language") >= 0) {
		text = sheet_field(sheet, r, "Language", &field);
		def->has_language = TRUE;
		def->language = LF_SKILL_NONE;
		if (text[0] != '\0') {
			g_autofree gchar *nick = NULL;

			nick = pascal_to_nick(text);
			if (lf_enum_from_nick(LF_TYPE_SKILL, nick, &value) && value != LF_SKILL_NONE) {
				def->language = value;
				report_column(report, "Language", TRUE);
			} else {
				g_message("enemy expansion: id %d: Language \"%s\" is not a skill librefall knows; "
				          "none", def->id, text);
				report_column(report, "Language", FALSE);
			}
		}
	}

	/* --- Spellbook --- */
	text = sheet_field(sheet, r, "Spellbook", &field);
	if (text[0] != '\0')
		report_column(report, "Spellbook", read_spellbook(text, def, tables) && def->has_spellbook);

	/* --- OnHit: a code of the table's on-hit list --- */
	text = sheet_field(sheet, r, "OnHit", &field);
	if (text[0] != '\0') {
		value = value_int(text, -1);
		if (value > 0 && on_hit_known(tables, value)) {
			def->on_hit = value;
			report_column(report, "OnHit", TRUE);
		} else {
			g_message("enemy expansion: id %d: OnHit \"%s\" is not a code librefall knows; its hits "
			          "do nothing more", def->id, text);
			report_column(report, "OnHit", FALSE);
		}
	}

	/* --- NoBlood: the bloodless splash, no blood marks --- */
	if (value_bool(sheet_field(sheet, r, "NoBlood", &field))) {
		gint64 index;

		def->no_blood = TRUE;
		if (lf_tables_lookup_int(tables, LF_ENEMY_EXPANSION_TABLE, "no-blood-index", &index))
			def->blood_index = (gint)index;
		report_column(report, "NoBlood", TRUE);
	}

	/*
	 * --- EquipmentTable: read, not applied.  The pack uses it only with
	 * Roleplay & Realism: Items' realistic enemy equipment (that mod's
	 * per-class kits, not ported); otherwise every enemy, its new classes
	 * too, is armed by Daggerfall Unity's stock rules for its own mobile
	 * id, which is what librefall does.  Counted, never applied. ---
	 */
	text = sheet_field(sheet, r, "EquipmentTable", &field);
	if (text[0] != '\0') {
		g_debug("enemy expansion: id %d: EquipmentTable \"%s\" needs Roleplay & Realism's "
		        "realistic equipment; armed by the stock rules", def->id, text);
		report_column(report, "EquipmentTable", FALSE);
	}
}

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
	gint chance_defaults[LF_MOBILE_ENEMY_MAX_FRAMES];
	gboolean no_spell_anims;
	guint n;
	guint v;

	def->behaviour = (LfMobileBehaviour)value_enum(LF_TYPE_MOBILE_BEHAVIOUR,
		sheet_field(sheet, r, "Behaviour", &field), def->behaviour, def->id, "Behaviour");
	/* "Skeletal" is no MobileAffinity member: the pack's undead that take
	 * the skeletal warrior's weapon rule */
	text = sheet_field(sheet, r, "Affinity", &field);
	if (g_ascii_strcasecmp(text, "Skeletal") == 0) {
		def->affinity = LF_MOBILE_AFFINITY_UNDEAD;
		def->skeletal = TRUE;
	} else {
		def->affinity = (LfMobileAffinity)value_enum(LF_TYPE_MOBILE_AFFINITY, text, def->affinity,
		                                             def->id, "Affinity");
	}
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
	chance_defaults[0] = 50;
	chance_defaults[1] = 25;
	(void)table_frames(tables, "attack-chance-defaults", chance_defaults);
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
		/* a sequence without its chance takes the pack's default (50 for
		 * the second, 25 for the third) */
		if (v > 0) {
			chance = g_strdup_printf("ChanceForAttack%u", v + 1);
			def->attack_chances[v] = n > 0 ? value_int(sheet_field(sheet, r, chance, &field),
			                                           chance_defaults[v - 1]) : 0;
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

/* ------------------------------------------------------------------ */
/* The corpse prefab and the pack's settings                             */

/* a number member of a JSON object (integers convert); FALSE when absent */
static gboolean
json_number(
	JsonObject  *object,
	const gchar *name,
	gdouble     *out
){
	JsonNode *node;
	GType type;

	node = json_object_get_member(object, name);
	if (node == NULL || !JSON_NODE_HOLDS_VALUE(node))
		return FALSE;
	type = json_node_get_value_type(node);
	if (type == G_TYPE_INT64)
		*out = (gdouble)json_node_get_int(node);
	else if (type == G_TYPE_DOUBLE)
		*out = json_node_get_double(node);
	else
		return FALSE;
	return TRUE;
}

/* @path parsed as JSON, NULL (logged) when it is not */
static JsonParser *
read_json(const gchar *path)
{
	g_autoptr(GError) error = NULL;
	JsonParser *parser;

	parser = json_parser_new();
	if (!json_parser_load_from_file(parser, path, &error)) {
		g_warning("enemy expansion: %s: %s; the file is skipped", path, error->message);
		g_object_unref(parser);
		return NULL;
	}
	return parser;
}

/*
 * read_corpse_prefab:
 * The prefab a pack puts on a corpse record (`<archive>_<record>` plus
 * the table's corpse-prefab suffix, a GameObject Daggerfall Unity puts
 * in place of that corpse billboard): a component with a RespawnTime
 * makes the corpse get back up after that many seconds, its AshArchive
 * and AshRecord the corpse that stays down.  A broken file is logged and
 * the corpse stays a corpse.
 */
static gboolean
read_corpse_prefab(
	LfVfs         *vfs,
	LfTables      *tables,
	LfMobileEnemy *def
){
	g_autoptr(JsonParser) parser = NULL;
	g_autofree gchar *suffix = NULL;
	g_autofree gchar *relative = NULL;
	g_autofree gchar *path = NULL;
	JsonNode *root;
	JsonArray *components;
	guint i;

	def->respawn_seconds = 0.0f;
	if (def->corpse_texture_archive <= 0)
		return FALSE;
	suffix = lf_tables_lookup_string(tables, LF_ENEMY_EXPANSION_TABLE, "corpse-prefab");
	if (suffix == NULL)
		return FALSE;
	relative = g_strdup_printf("%d_%d%s", def->corpse_texture_archive, def->corpse_texture_record,
	                           suffix);
	path = lf_vfs_find_override(vfs, relative, NULL);
	if (path == NULL)
		return FALSE;
	parser = read_json(path);
	if (parser == NULL)
		return FALSE;
	root = json_parser_get_root(parser);
	if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root) ||
	    !json_object_has_member(json_node_get_object(root), "Components") ||
	    !JSON_NODE_HOLDS_ARRAY(json_object_get_member(json_node_get_object(root), "Components")))
		return FALSE;
	components = json_object_get_array_member(json_node_get_object(root), "Components");
	for (i = 0; i < json_array_get_length(components); i++) {
		JsonNode *node;
		JsonObject *component;
		gdouble seconds;
		gdouble ash;

		node = json_array_get_element(components, i);
		if (!JSON_NODE_HOLDS_OBJECT(node))
			continue;
		component = json_node_get_object(node);
		if (!json_number(component, "RespawnTime", &seconds) || seconds <= 0.0)
			continue;
		def->respawn_seconds = (gfloat)seconds;
		def->ash_texture_archive = json_number(component, "AshArchive", &ash) ? (gint)ash : 0;
		def->ash_texture_record = json_number(component, "AshRecord", &ash) ? (gint)ash : 0;
		return TRUE;
	}
	return FALSE;
}

/*
 * read_setting:
 * The value of toggle @key of the pack's settings.  dfmod-settings: a
 * mounted bundle that declares the key decides (the top one), through
 * lf_dfmod_get_setting_boolean(): the player's value from the settings
 * window first, else the bundle's default.  Without such a bundle, the
 * loose copies of the table's mod-settings file on the VFS (the top one
 * deciding): Daggerfall Unity's ModSettings layout, Sections[].Keys[]
 * with Name and Value.  Returns FALSE when nothing has the key.
 */
static gboolean
read_setting(
	LfVfs       *vfs,
	LfTables    *tables,
	const gchar *key,
	gboolean    *out_value
){
	g_autoptr(GPtrArray) paths = NULL;
	g_autofree gchar *file = NULL;
	gboolean found;
	guint p;

	found = FALSE;
	if (key == NULL)
		return FALSE;

	/* --- a bundle declaring it: the player's value or its default --- */
	{
		g_autoptr(GPtrArray) sources = NULL;
		guint i;

		sources = lf_vfs_get_sources(vfs);
		for (i = 0; sources != NULL && i < sources->len; i++) {
			LfModSetting *setting;
			GObject *source;

			source = (GObject *)g_ptr_array_index(sources, i);
			if (!LF_IS_DFMOD(source))
				continue;
			setting = lf_dfmod_find_setting(LF_DFMOD(source), NULL, key);
			if (setting == NULL || lf_mod_setting_get_kind(setting) != LF_MOD_SETTING_KIND_BOOL)
				continue;
			*out_value = lf_dfmod_get_setting_boolean(LF_DFMOD(source), NULL, key, FALSE);
			return TRUE;
		}
	}

	/* --- loose files --- */
	file = lf_tables_lookup_string(tables, LF_ENEMY_EXPANSION_TABLE, "mod-settings/file");
	if (file == NULL)
		return FALSE;
	paths = lf_vfs_find_override_all(vfs, file, NULL);
	for (p = 0; paths != NULL && p < paths->len; p++) {
		g_autoptr(JsonParser) parser = NULL;
		JsonNode *root;
		JsonArray *sections;
		guint s;

		parser = read_json((const gchar *)g_ptr_array_index(paths, p));
		if (parser == NULL)
			continue;
		root = json_parser_get_root(parser);
		if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root) ||
		    !json_object_has_member(json_node_get_object(root), "Sections") ||
		    !JSON_NODE_HOLDS_ARRAY(json_object_get_member(json_node_get_object(root), "Sections")))
			continue;
		sections = json_object_get_array_member(json_node_get_object(root), "Sections");
		for (s = 0; s < json_array_get_length(sections); s++) {
			JsonNode *section;
			JsonArray *keys;
			guint k;

			section = json_array_get_element(sections, s);
			if (!JSON_NODE_HOLDS_OBJECT(section) ||
			    !json_object_has_member(json_node_get_object(section), "Keys") ||
			    !JSON_NODE_HOLDS_ARRAY(json_object_get_member(json_node_get_object(section), "Keys")))
				continue;
			keys = json_object_get_array_member(json_node_get_object(section), "Keys");
			for (k = 0; k < json_array_get_length(keys); k++) {
				JsonNode *entry;
				JsonObject *object;
				JsonNode *value;

				entry = json_array_get_element(keys, k);
				if (!JSON_NODE_HOLDS_OBJECT(entry))
					continue;
				object = json_node_get_object(entry);
				if (g_strcmp0(json_object_get_string_member_with_default(object, "Name", ""), key) != 0)
					continue;
				value = json_object_get_member(object, "Value");
				if (value == NULL || !JSON_NODE_HOLDS_VALUE(value) ||
				    json_node_get_value_type(value) != G_TYPE_BOOLEAN)
					continue;
				*out_value = json_node_get_boolean(value);
				found = TRUE;
			}
		}
	}
	return found;
}

/* counts of what one preparation did, for the summary line */
typedef struct {
	guint added;
	guint changed;
	guint skipped;
	guint tables;
} Counts;

/* the quest foe rows of @catalog's last load, made when missing */
static GHashTable *
quest_foes_of(LfEnemyCatalog *catalog)
{
	GHashTable *rows;

	rows = (GHashTable *)g_object_get_data(G_OBJECT(catalog), QUEST_FOES_KEY);
	if (rows == NULL) {
		rows = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
		g_object_set_data_full(G_OBJECT(catalog), QUEST_FOES_KEY, rows,
		                       (GDestroyNotify)g_hash_table_unref);
	}
	return rows;
}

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
	GHashTable *report;
	guint s;

	report = report_of(catalog);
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
			/* --- the columns past the classic ones (an enemy that is
			 * added only) --- */
			read_extras(sheet, r, def, tables, report);

			/* --- a corpse that gets back up; dfmod-settings: the
			 * pack's DisableTrollRespawn is asked when it would rise
			 * (respawn_disabled()), so the player's change applies live --- */
			if (read_corpse_prefab(vfs, tables, def))
				report_column(report, "corpse-prefab", TRUE);

			text = sheet_field(sheet, r, "Career", &field);
			career = career_for(careers, text[0] != '\0' ? text : name, name);
			lf_enemy_catalog_insert(catalog, def, career);
			g_hash_table_remove(skipped, GINT_TO_POINTER(id));
			counts->added++;

			/* --- its row for quests: "<id>, <Name_with_underscores>"
			 * (lf_enemy_expansion_register_quest_foes()) --- */
			if (name[0] != '\0') {
				g_autofree gchar *quest_name = NULL;

				quest_name = g_strdelimit(g_strdup(name), " ", '_');
				g_hash_table_replace(quest_foes_of(catalog), GINT_TO_POINTER(id),
				                     g_strdup_printf("%d, %s", id, quest_name));
			}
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

/*
 * The encounter tables.  Daggerfall Enemy Expansion keeps tables by name
 * (DefaultTableReplacement's first column), each listed under the
 * indices of its "Table Indices"; an index may so have several.  A row
 * whose name is already known replaces that table's entries (and, when
 * it gives other indices, moves it: off its old indices, onto the end of
 * the new ones' lists); a new name is a new table.  The classic list of
 * each index is a table too, named by the table's default-tables
 * (DefaultCrypt ...), added after the pack's rows unless a row has that
 * name.  The order of each index's list is what the seeded dungeon pick
 * indexes, so it is kept as rows come (docs/entity/enemy-expansion.org,
 * "Encounter tables").
 */
typedef struct {
	gchar    *name;      /* as the row spells it */
	GArray   *indices;   /* guint */
	GArray   *ids;       /* gint, the entries */
	gboolean  from_pack; /* a row gave it (not only the classic list) */
} NamedTable;

static void
named_table_free(NamedTable *table)
{
	g_free(table->name);
	g_array_unref(table->indices);
	g_array_unref(table->ids);
	g_free(table);
}

/* "9", "{19, 20}", "[1;2]": the indices of a row (empty: none given) */
static GArray *
parse_indices(const gchar *text)
{
	g_auto(GStrv) parts = NULL;
	g_autofree gchar *inner = NULL;
	GArray *out;
	guint i;

	out = g_array_new(FALSE, FALSE, sizeof(guint));
	inner = g_strdup(text != NULL ? text : "");
	g_strdelimit(inner, "{}[]", ' ');
	parts = g_strsplit_set(inner, ",; |", -1);
	for (i = 0; parts[i] != NULL; i++) {
		gint index;

		if (parts[i][0] == '\0')
			continue;
		index = value_int(parts[i], -1);
		if (index >= 0) {
			guint u;

			u = (guint)index;
			g_array_append_val(out, u);
		}
	}
	return out;
}

/* an index's lists (NULL: none); the tables are @named's */
static void
free_lists(gpointer data)
{
	if (data != NULL)
		g_ptr_array_unref((GPtrArray *)data);
}

/* the lists of index @index (made when missing) */
static GPtrArray *
index_lists(
	GPtrArray *by_index,
	guint      index
){
	if (index >= by_index->len)
		g_ptr_array_set_size(by_index, index + 1);
	if (g_ptr_array_index(by_index, index) == NULL)
		g_ptr_array_index(by_index, index) = g_ptr_array_new();
	return (GPtrArray *)g_ptr_array_index(by_index, index);
}

static gboolean
same_indices(
	GArray *a,
	GArray *b
){
	return a->len == b->len && memcmp(a->data, b->data, a->len * sizeof(guint)) == 0;
}

/* one row of a DefaultTableReplacement sheet into @named / @by_index */
static void
read_table_row(
	const Sheet *sheet,
	guint        r,
	gboolean     has_indices,
	GHashTable  *named,
	GPtrArray   *by_index
){
	g_autoptr(GArray) indices = NULL;
	g_autofree gchar *key = NULL;
	gchar **fields;
	NamedTable *table;
	guint first;
	guint n;
	guint i;

	fields = (gchar **)g_ptr_array_index(sheet->rows, r);
	n = g_strv_length(fields);
	/* the pack needs a name and 20 entries (21 columns); shorter rows
	 * are logged and skipped as it does */
	if (n < 21 || g_strstrip(fields[0])[0] == '\0') {
		g_message("enemy expansion: %s: row %u has too few columns; it is skipped", sheet->path, r + 1);
		return;
	}
	first = has_indices ? 2 : 1;
	indices = has_indices ? parse_indices(fields[1]) : g_array_new(FALSE, FALSE, sizeof(guint));
	key = g_ascii_strdown(fields[0], -1);
	table = (NamedTable *)g_hash_table_lookup(named, key);
	if (table == NULL) {
		if (!has_indices || indices->len == 0) {
			g_message("enemy expansion: %s: table \"%s\" names no table indices; it is skipped",
			          sheet->path, fields[0]);
			return;
		}
		table = g_new0(NamedTable, 1);
		table->name = g_strdup(fields[0]);
		table->indices = g_array_ref(indices);
		table->ids = g_array_new(FALSE, FALSE, sizeof(gint));
		g_hash_table_insert(named, g_steal_pointer(&key), table);
		for (i = 0; i < table->indices->len; i++)
			g_ptr_array_add(index_lists(by_index, g_array_index(table->indices, guint, i)), table);
	} else if (indices->len > 0 && !same_indices(indices, table->indices)) {
		/* moved: off the old indices, onto the end of the new ones */
		for (i = 0; i < table->indices->len; i++)
			g_ptr_array_remove(index_lists(by_index, g_array_index(table->indices, guint, i)), table);
		g_array_unref(table->indices);
		table->indices = g_array_ref(indices);
		for (i = 0; i < table->indices->len; i++)
			g_ptr_array_add(index_lists(by_index, g_array_index(table->indices, guint, i)), table);
	}

	/* --- the entries (an unreadable one is -1: the classic slot) --- */
	table->from_pack = TRUE;
	g_array_set_size(table->ids, 0);
	for (i = first; i < n; i++) {
		gint id;

		id = value_int(g_strstrip(fields[i]), -1);
		g_array_append_val(table->ids, id);
	}
}

/* the classic list of @index as the table named @name (no pack row has it) */
static void
add_default_table(
	LfEnemyCatalog *catalog,
	GHashTable     *named,
	GPtrArray      *by_index,
	guint           index,
	const gchar    *name
){
	g_autofree gchar *key = NULL;
	const gint *classic;
	NamedTable *table;
	guint length;
	guint u;

	key = g_ascii_strdown(name, -1);
	if (g_hash_table_contains(named, key))
		return;
	classic = lf_enemy_catalog_get_classic_encounters(catalog, index, &length);
	if (classic == NULL)
		return;
	table = g_new0(NamedTable, 1);
	table->name = g_strdup(name);
	table->indices = g_array_new(FALSE, FALSE, sizeof(guint));
	u = index;
	g_array_append_val(table->indices, u);
	table->ids = g_array_new(FALSE, FALSE, sizeof(gint));
	g_array_append_vals(table->ids, classic, length);
	g_hash_table_insert(named, g_steal_pointer(&key), table);
	g_ptr_array_add(index_lists(by_index, index), table);
}

/*
 * replace_encounters:
 * Every index a pack names gets its candidate lists in the catalog
 * (lf_enemy_catalog_add_encounter_candidate(), an entry naming an enemy
 * the catalog lacks keeping the classic list's entry in that slot) and
 * its first one selected until a dungeon entry or a climate change picks
 * again (lf_enemy_expansion_attach()).
 */
static void
replace_encounters(
	LfEnemyCatalog *catalog,
	LfTables       *tables,
	GPtrArray      *sheets,
	Counts         *counts
){
	g_autoptr(GHashTable) named = NULL;
	g_autoptr(GPtrArray) by_index = NULL;
	g_autoptr(GVariant) defaults = NULL;
	guint s;
	guint t;

	named = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)named_table_free);
	by_index = g_ptr_array_new_with_free_func(free_lists);

	/* --- the pack's rows, every mod's sheet bottom first --- */
	for (s = 0; s < sheets->len; s++) {
		Sheet *sheet;
		gboolean has_indices;
		guint r;

		sheet = (Sheet *)g_ptr_array_index(sheets, s);
		if (sheet->columns < 21) {
			g_message("enemy expansion: %s: a table file needs 21 columns or more; it is skipped",
			          sheet->path);
			continue;
		}
		has_indices = sheet_column(sheet, "Table Indices") == 1;
		for (r = 1; r < sheet->rows->len; r++)
			read_table_row(sheet, r, has_indices, named, by_index);
	}
	if (by_index->len == 0)
		return;

	/* --- the classic list of each index the pack did not name --- */
	defaults = lf_tables_lookup(tables, LF_ENEMY_EXPANSION_TABLE, "default-tables");
	if (defaults != NULL && g_variant_is_container(defaults)) {
		for (t = 0; t < g_variant_n_children(defaults); t++) {
			g_autoptr(GVariant) child = NULL;
			g_autoptr(GVariant) name = NULL;

			child = g_variant_get_child_value(defaults, t);
			name = g_variant_is_of_type(child, G_VARIANT_TYPE_VARIANT) ? g_variant_get_variant(child)
			                                                           : g_variant_ref(child);
			if (g_variant_is_of_type(name, G_VARIANT_TYPE_STRING))
				add_default_table(catalog, named, by_index, t, g_variant_get_string(name, NULL));
		}
	}

	/* --- into the catalog: every index's candidates, the first in use --- */
	for (t = 0; t < by_index->len; t++) {
		GPtrArray *lists;
		const gint *classic;
		guint length;
		guint c;

		lists = (GPtrArray *)g_ptr_array_index(by_index, t);
		if (lists == NULL || lists->len == 0)
			continue;
		/* an index only its classic list names stays as it is */
		for (c = 0; c < lists->len; c++) {
			if (((NamedTable *)g_ptr_array_index(lists, c))->from_pack)
				break;
		}
		if (c == lists->len)
			continue;
		classic = lf_enemy_catalog_get_classic_encounters(catalog, t, &length);
		if (classic == NULL) {
			g_debug("enemy expansion: no encounter table %u to replace", t);
			continue;
		}
		lf_enemy_catalog_clear_encounter_candidates(catalog, t);
		for (c = 0; c < lists->len; c++) {
			NamedTable *table;
			g_autoptr(GArray) merged = NULL;
			guint n;

			table = (NamedTable *)g_ptr_array_index(lists, c);
			merged = g_array_new(FALSE, FALSE, sizeof(gint));
			for (n = 0; n < table->ids->len; n++) {
				gint id;

				id = g_array_index(table->ids, gint, n);
				if (id < 0 || lf_enemy_catalog_lookup(catalog, id) == NULL)
					id = classic[MIN(n, length - 1)];
				g_array_append_val(merged, id);
			}
			if (!lf_enemy_catalog_add_encounter_candidate(catalog, t, (const gint *)(gpointer)merged->data,
			                                              merged->len))
				g_message("enemy expansion: encounter table \"%s\" (index %u) cannot be used; "
				          "it is skipped", table->name, t);
		}
		if (lf_enemy_catalog_select_encounters(catalog, t, 0))
			counts->tables++;
		if (lf_enemy_catalog_get_encounter_candidate_count(catalog, t) > 1)
			g_debug("enemy expansion: encounter index %u has %u tables", t,
			        lf_enemy_catalog_get_encounter_candidate_count(catalog, t));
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

/* one line: how many rows set each extra column and how many apply */
static void
log_columns(LfEnemyCatalog *catalog)
{
	static const gchar *const columns[] = {
		"Group", "Language", "Spellbook", "OnHit", "NoBlood", "EquipmentTable", "corpse-prefab"
	};
	g_autoptr(GString) line = NULL;
	guint i;

	line = g_string_new(NULL);
	for (i = 0; i < G_N_ELEMENTS(columns); i++) {
		guint set;
		guint applied;

		if (!lf_enemy_expansion_get_column_report(catalog, columns[i], &set, &applied))
			continue;
		g_string_append_printf(line, "%s%s %u/%u", line->len > 0 ? ", " : "", columns[i], applied, set);
	}
	if (line->len > 0)
		g_message("enemy expansion: columns applied: %s", line->str);
}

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
	g_autofree gchar *setting = NULL;
	gboolean respawn_off;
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

	/* --- this load's report; the pack's settings first --- */
	g_object_set_data(G_OBJECT(catalog), REPORT_KEY, NULL);
	g_object_set_data(G_OBJECT(catalog), QUEST_FOES_KEY, NULL);
	respawn_off = FALSE;
	setting = lf_tables_lookup_string(tables, LF_ENEMY_EXPANSION_TABLE, "mod-settings/corpse-respawn-off");
	if (read_setting(vfs, tables, setting, &respawn_off)) {
		g_autofree gchar *column = NULL;

		column = g_strconcat("setting:", setting, NULL);
		report_column(report_of(catalog), column, TRUE);
		g_debug("enemy expansion: %s = %s", setting, respawn_off ? "true" : "false");
	}
	add_new_enemies(catalog, tables, vfs, monsters, careers, FALSE, skipped, &counts);
	add_new_enemies(catalog, tables, vfs, classes, careers, TRUE, skipped, &counts);
	change_classic(catalog, vfs, monster_changes, &counts);
	change_classic(catalog, vfs, class_changes, &counts);
	replace_encounters(catalog, tables, encounters, &counts);

	if (counts.added + counts.changed + counts.tables + counts.skipped > 0)
		g_message("enemy expansion: %u new enemies, %u classic enemies changed, %u encounter "
		          "tables replaced, %u left out without sprites", counts.added, counts.changed,
		          counts.tables, counts.skipped);
	log_columns(catalog);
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

/* ------------------------------------------------------------------ */
/* Corpses that get back up                                             */

/*
 * Daggerfall Enemy Expansion's troll corpse (its public C#,
 * BestiaryTrollCorpse*.cs, read as a behaviour reference only: the
 * repository has no licence, nothing of it is copied): the dead troll's
 * body is replaced by a corpse that is an entity of its own, one hit
 * point, the troll's career (its tolerances: fire a critical weakness,
 * magic resisted), no loot, reachable by spells but not by weapons.
 * Struck while it waits, it turns to ash (the prefab's ash record) with
 * Daggerfall Unity's "%s just died." line; otherwise, after the
 * prefab's RespawnTime of play, a new troll rises in its place with
 * "The %s has recovered from its injuries.".  The pack's
 * DisableTrollRespawn stops the wait (the corpse still burns).  The
 * time left is saved.
 *
 * Here the dead LfEnemy is that corpse: its corpse container (the loot)
 * is removed at death, it gets one point of corpse health
 * (lf_entity_set_corpse_health(): spells reach it, lf_entity_damage()
 * lowers it, weapons skip the dead) and its wait rides its own record
 * (lf_enemy_set_respawn_left(), "respawn-left").
 */

#define RESPAWN_DATA_KEY "lf-enemy-expansion-respawns"
#define RESPAWN_OWNER    "enemy-expansion"
/* how often the dead are looked over (seconds) */
#define RESPAWN_SCAN     (0.25)
/* the corpse's hit points (BestiaryTrollCorpseEntity) */
#define CORPSE_HEALTH    (1)
/* object data marking an enemy this session armed (a restored copy of
 * the same load id is a new object, armed again) */
#define ARMED_KEY        "lf-enemy-expansion-armed"

typedef struct {
	LfSession  *session;    /* weak */
	LfHookBus  *hooks;      /* owned */
	guint       hook_died;
	guint       hook_update;
	guint       hook_pixel;
	guint       hook_enter;
	guint       hook_exit;
	GHashTable *armed;      /* gint64 load id of a corpse waiting (owned keys) */
	gdouble     scan_left;
	gboolean    disabled;   /* DisableTrollRespawn as of the last scan */
	gint        climate;    /* the climate of the last map pixel, -1 none */
} Respawns;

static void
respawns_free(gpointer data)
{
	Respawns *self;

	self = (Respawns *)data;
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect(self->hooks, self->hook_died);
		lf_hook_bus_disconnect(self->hooks, self->hook_update);
		lf_hook_bus_disconnect(self->hooks, self->hook_pixel);
		lf_hook_bus_disconnect(self->hooks, self->hook_enter);
		lf_hook_bus_disconnect(self->hooks, self->hook_exit);
		g_object_unref(self->hooks);
	}
	g_clear_weak_pointer(&self->session);
	g_hash_table_unref(self->armed);
	g_free(self);
}

/* the ash corpse of a burnt enemy, on its billboard */
static void
show_ash(LfEnemy *enemy)
{
	const LfMobileEnemy *def;

	def = lf_enemy_get_definition(enemy);
	if (def == NULL || def->ash_texture_archive <= 0)
		return;
	if (lf_enemy_get_billboard(enemy) != NULL)
		lf_mobile_billboard_set_corpse_texture(lf_enemy_get_billboard(enemy), def->ash_texture_archive,
		                                       def->ash_texture_record);
}

/* whether @entity is an enemy whose corpse gets back up */
static LfEnemy *
respawning(gpointer entity)
{
	const LfMobileEnemy *def;

	if (entity == NULL || !LF_IS_ENEMY(entity))
		return NULL;
	def = lf_enemy_get_definition(LF_ENEMY(entity));
	return def != NULL && def->respawn_seconds > 0.0f ? LF_ENEMY(entity) : NULL;
}

/*
 * respawn_disabled:
 * dfmod-settings: the pack's DisableTrollRespawn as it is now (the
 * player's value in the settings window, else the pack's default), read
 * through the session's VFS at every look over the dead.
 */
static gboolean
respawn_disabled(Respawns *self)
{
	g_autofree gchar *key = NULL;
	LfAssets *assets;
	LfTables *tables;
	gboolean off;

	if (self->session == NULL)
		return FALSE;
	assets = lf_session_get_assets(self->session);
	tables = lf_session_get_tables(self->session);
	if (assets == NULL || tables == NULL)
		return FALSE;
	key = lf_tables_lookup_string(tables, LF_ENEMY_EXPANSION_TABLE, "mod-settings/corpse-respawn-off");
	off = FALSE;
	return read_setting(lf_assets_get_vfs(assets), tables, key, &off) && off;
}

/* the enemy's name as the pack says it (its catalog name), for the lines */
static const gchar *
enemy_name(
	Respawns *self,
	LfEnemy  *enemy
){
	LfEnemyCatalog *catalog;
	const gchar *name;

	catalog = self->session != NULL ? lf_session_get_enemies(self->session) : NULL;
	name = catalog != NULL ? lf_enemy_catalog_get_name(catalog, lf_enemy_get_mobile_id(enemy)) : NULL;
	return name != NULL ? name : lf_entity_get_name(LF_ENTITY(enemy));
}

/* the table's line @key with the enemy's name, posted */
static void
post_line(
	Respawns    *self,
	const gchar *key,
	const gchar *fallback,
	const gchar *name
){
	g_autofree gchar *format = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *path = NULL;
	LfTables *tables;
	const gchar *percent;

	tables = lf_session_get_tables(self->session);
	path = g_strconcat("messages/", key, NULL);
	format = tables != NULL ? lf_tables_lookup_string(tables, LF_ENEMY_EXPANSION_TABLE, path) : NULL;
	/* one %s, the name; anything else is not trusted as a format */
	percent = format != NULL ? strchr(format, '%') : NULL;
	if (format == NULL || percent == NULL || percent[1] != 's' || strchr(percent + 1, '%') != NULL) {
		g_free(format);
		format = g_strdup(fallback);
		percent = strchr(format, '%');
	}
	text = g_strdup_printf("%.*s%s%s", (gint)(percent - format), format, name, percent + 2);
	lf_session_post_message(self->session, text);
}

/*
 * make_corpse:
 * A dead enemy whose corpse gets back up becomes that corpse: no loot
 * (the pack's corpse is no loot container; what it carried is gone, a
 * restored older save's container too), one hit point for spells, and
 * its wait: the time a save kept, else the prefab's whole time.
 */
static void
make_corpse(
	Respawns *self,
	LfEnemy  *enemy
){
	LfLootSystem *loot;
	LfContainer *corpse;

	corpse = lf_enemy_get_corpse(enemy);
	loot = lf_session_get_loot(self->session);
	if (corpse != NULL) {
		g_autoptr(LfContainer) hold = NULL;

		hold = (LfContainer *)g_object_ref(corpse);
		lf_enemy_set_corpse(enemy, NULL);
		if (loot != NULL)
			lf_loot_system_remove(loot, hold);
	}
	lf_entity_set_corpse_health(LF_ENTITY(enemy), CORPSE_HEALTH);
	if (lf_enemy_get_respawn_left(enemy) < 0.0)
		lf_enemy_set_respawn_left(enemy, (gdouble)lf_enemy_get_definition(enemy)->respawn_seconds);
	g_object_set_data(G_OBJECT(enemy), ARMED_KEY, GINT_TO_POINTER(1));
}

/* make_corpse(), and the corpse joins the ones looked after */
static void
arm(
	Respawns *self,
	LfEnemy  *enemy
){
	gint64 load_id;

	make_corpse(self, enemy);
	load_id = (gint64)lf_entity_get_load_id(LF_ENTITY(enemy));
	if (!g_hash_table_contains(self->armed, &load_id))
		g_hash_table_add(self->armed, g_memdup2(&load_id, sizeof(load_id)));
}

/* struck while it waited: ash, down for good */
static void
burn(
	Respawns *self,
	LfEnemy  *enemy
){
	lf_enemy_set_burnt(enemy, TRUE);
	lf_enemy_set_respawn_left(enemy, -1.0);
	lf_entity_set_corpse_health(LF_ENTITY(enemy), 0);
	show_ash(enemy);
	post_line(self, "burnt", "%s just died.", enemy_name(self, enemy));
	g_debug("enemy expansion: %s (load id %" G_GUINT64_FORMAT ") burnt to ash", enemy_name(self, enemy),
	        lf_entity_get_load_id(LF_ENTITY(enemy)));
}

/*
 * rise:
 * The wait is over: a new enemy of the same kind stands where the
 * corpse lay (its own load id, gear and health, as the pack spawns a new
 * troll), and the corpse is gone.
 */
static void
rise(
	Respawns        *self,
	LfEntityManager *entities,
	LfEnemy         *enemy
){
	g_autoptr(LfEnemy) hold = NULL;
	g_autoptr(GError) error = NULL;
	LfEnemy *risen;
	gfloat feet[3];

	hold = (LfEnemy *)g_object_ref(enemy);
	lf_entity_get_position(LF_ENTITY(enemy), feet);
	lf_entity_set_corpse_health(LF_ENTITY(enemy), 0);
	lf_enemy_set_respawn_left(enemy, -1.0);
	lf_entity_manager_remove(entities, LF_ENTITY(enemy));
	risen = lf_entity_manager_spawn_enemy(entities, lf_enemy_get_mobile_id(enemy), feet, &error);
	if (risen == NULL) {
		g_warning("enemy expansion: %s cannot rise again: %s", enemy_name(self, enemy), error->message);
		return;
	}
	lf_enemy_set_hostile(risen, TRUE);
	post_line(self, "recovered", "The %s has recovered from its injuries.", enemy_name(self, risen));
	g_debug("enemy expansion: %s rose again (load id %" G_GUINT64_FORMAT ")", enemy_name(self, risen),
	        lf_entity_get_load_id(LF_ENTITY(risen)));
}

/* a death: a respawning enemy's body becomes its corpse at once (before
 * anyone can loot it) */
static gboolean
on_entity_died(
	LfHookEvent *event,
	gpointer     user_data
){
	Respawns *self;
	LfEnemy *enemy;

	self = (Respawns *)user_data;
	enemy = respawning(lf_hook_event_get_subject(event));
	if (self->session == NULL || enemy == NULL || lf_enemy_is_burnt(enemy))
		return FALSE;
	arm(self, enemy);
	return FALSE;
}

/*
 * look_over:
 * Every dead enemy whose corpse gets back up and is not armed yet (a
 * restored save, a revisit): a burnt one shows its ash, any other
 * becomes its corpse again with the time it had left.
 */
static void
look_over(
	Respawns        *self,
	LfEntityManager *entities
){
	guint i;

	self->disabled = respawn_disabled(self);
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEnemy *enemy;
		gint64 load_id;

		enemy = respawning(lf_entity_manager_get_entity(entities, i));
		if (enemy == NULL || !lf_entity_is_dead(LF_ENTITY(enemy)))
			continue;
		if (lf_enemy_is_burnt(enemy)) {
			show_ash(enemy);
			continue;
		}
		load_id = (gint64)lf_entity_get_load_id(LF_ENTITY(enemy));
		if (!g_hash_table_contains(self->armed, &load_id) ||
		    g_object_get_data(G_OBJECT(enemy), ARMED_KEY) == NULL)
			arm(self, enemy);
	}
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(GPtrArray) burnt = NULL;
	g_autoptr(GPtrArray) due = NULL;
	Respawns *self;
	LfEntityManager *entities;
	GHashTableIter iter;
	gpointer key;
	gdouble delta;
	guint i;

	self = (Respawns *)user_data;
	if (self->session == NULL)
		return FALSE;
	entities = lf_session_get_entities(self->session);
	if (entities == NULL)
		return FALSE;
	delta = lf_hook_event_get_double(event, "delta", 0.0);
	if (!(delta > 0.0))
		return FALSE;

	/* --- the newly dead (and the restored) become corpses --- */
	self->scan_left -= delta;
	if (self->scan_left <= 0.0) {
		self->scan_left = RESPAWN_SCAN;
		look_over(self, entities);
	}

	/* --- the corpses: struck ones burn, the others wait (unless the
	 * setting holds them), the due ones rise; collected first --- */
	burnt = g_ptr_array_new_with_free_func(g_object_unref);
	due = g_ptr_array_new_with_free_func(g_object_unref);
	g_hash_table_iter_init(&iter, self->armed);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		LfEntity *entity;
		LfEnemy *enemy;
		gdouble left;

		entity = lf_entity_manager_find(entities, (guint64)*(gint64 *)key);
		enemy = respawning(entity);
		if (enemy == NULL || !lf_entity_is_dead(entity) || lf_enemy_is_burnt(enemy)) {
			g_hash_table_iter_remove(&iter);
			continue;
		}
		/* a restored copy of the same load id: armed again first */
		if (g_object_get_data(G_OBJECT(enemy), ARMED_KEY) == NULL)
			make_corpse(self, enemy);
		if (lf_entity_get_corpse_health(entity) <= 0) {
			g_ptr_array_add(burnt, g_object_ref(enemy));
			g_hash_table_iter_remove(&iter);
			continue;
		}
		if (self->disabled)
			continue;
		left = lf_enemy_get_respawn_left(enemy) - delta;
		lf_enemy_set_respawn_left(enemy, MAX(left, 0.0));
		if (left <= 0.0) {
			g_ptr_array_add(due, g_object_ref(enemy));
			g_hash_table_iter_remove(&iter);
		}
	}
	for (i = 0; i < burnt->len; i++)
		burn(self, LF_ENEMY(g_ptr_array_index(burnt, i)));
	for (i = 0; i < due->len; i++)
		rise(self, entities, LF_ENEMY(g_ptr_array_index(due, i)));
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Encounter tables picked again outside                                */

/*
 * The exterior tables with several candidates are picked again at
 * random, as Daggerfall Enemy Expansion does on Daggerfall Unity's
 * climate change (the climate's day and night tables) and on entering a
 * location's area (its city-night table); leaving the area picks the
 * day and night tables again.  map-pixel-changed carries the climate and
 * comes before location-exit and location-enter.
 */
static void
repick(
	Respawns *self,
	gint      which
){
	LfEnemyCatalog *catalog;
	gint table;

	catalog = self->session != NULL ? lf_session_get_enemies(self->session) : NULL;
	table = lf_encounters_get_climate_table(self->climate, which);
	if (catalog == NULL || table < 0)
		return;
	if (lf_enemy_catalog_select_random_encounters(catalog, (guint)table,
	                                              lf_session_get_random(self->session)) >= 0)
		g_debug("enemy expansion: encounter table %d picked %d", table,
		        lf_enemy_catalog_get_selected_encounters(catalog, (guint)table));
}

static gboolean
on_map_pixel_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	Respawns *self;
	gint climate;

	self = (Respawns *)user_data;
	climate = (gint)lf_hook_event_get_int(event, "climate", -1);
	if (climate == self->climate)
		return FALSE;
	self->climate = climate;
	repick(self, 1);
	repick(self, 2);
	return FALSE;
}

static gboolean
on_location_enter(
	LfHookEvent *event,
	gpointer     user_data
){
	/* the overworld's entry carries the pixel; the viewer's has none */
	if (lf_hook_event_get_int(event, "map-x", -1) < 0)
		return FALSE;
	repick((Respawns *)user_data, 0);
	return FALSE;
}

static gboolean
on_location_exit(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	repick((Respawns *)user_data, 1);
	repick((Respawns *)user_data, 2);
	return FALSE;
}

void
lf_enemy_expansion_attach(LfSession *session)
{
	Respawns *self;

	g_return_if_fail(LF_IS_SESSION(session));

	if (g_object_get_data(G_OBJECT(session), RESPAWN_DATA_KEY) != NULL ||
	    lf_session_get_hooks(session) == NULL)
		return;
	self = g_new0(Respawns, 1);
	g_set_weak_pointer(&self->session, session);
	self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
	self->armed = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->climate = -1;
	/* late: after the death's corpse and loot were made */
	self->hook_died = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ENTITY_DIED, RESPAWN_OWNER,
	                                           on_entity_died, self, NULL, 900);
	self->hook_update = lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE, RESPAWN_OWNER,
	                                             on_post_update, self, NULL, 0);
	self->hook_pixel = lf_hook_bus_connect_full(self->hooks, LF_HOOK_MAP_PIXEL_CHANGED, RESPAWN_OWNER,
	                                            on_map_pixel_changed, self, NULL, 0);
	self->hook_enter = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOCATION_ENTER, RESPAWN_OWNER,
	                                            on_location_enter, self, NULL, 0);
	self->hook_exit = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOCATION_EXIT, RESPAWN_OWNER,
	                                           on_location_exit, self, NULL, 0);
	g_object_set_data_full(G_OBJECT(session), RESPAWN_DATA_KEY, self, respawns_free);
}

gboolean
lf_enemy_expansion_get_column_report(
	LfEnemyCatalog *catalog,
	const gchar    *column,
	guint          *out_set,
	guint          *out_applied
){
	GHashTable *report;
	ColumnCount *count;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(catalog), FALSE);
	g_return_val_if_fail(column != NULL, FALSE);

	report = (GHashTable *)g_object_get_data(G_OBJECT(catalog), REPORT_KEY);
	count = report != NULL ? (ColumnCount *)g_hash_table_lookup(report, column) : NULL;
	if (out_set != NULL)
		*out_set = count != NULL ? count->set : 0;
	if (out_applied != NULL)
		*out_applied = count != NULL ? count->applied : 0;
	return count != NULL;
}

/* ascending ids, so the rows go in in the pack's order */
static gint
compare_ids(
	gconstpointer a,
	gconstpointer b
){
	gint x;
	gint y;

	x = GPOINTER_TO_INT(*(gconstpointer const *)a);
	y = GPOINTER_TO_INT(*(gconstpointer const *)b);
	return (x > y) - (x < y);
}

guint
lf_enemy_expansion_register_quest_foes(
	LfEnemyCatalog   *catalog,
	LfQuestDfuTables *tables
){
	g_autoptr(GPtrArray) ids = NULL;
	g_autoptr(GPtrArray) rows = NULL;
	g_autoptr(GError) error = NULL;
	GHashTable *foes;
	GHashTableIter iter;
	gpointer key;
	guint added;
	guint i;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(catalog), 0);
	g_return_val_if_fail(LF_IS_QUEST_DFU_TABLES(tables), 0);

	foes = (GHashTable *)g_object_get_data(G_OBJECT(catalog), QUEST_FOES_KEY);
	if (foes == NULL || g_hash_table_size(foes) == 0)
		return 0;
	ids = g_ptr_array_new();
	g_hash_table_iter_init(&iter, foes);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(ids, key);
	g_ptr_array_sort(ids, compare_ids);

	/* --- a name the table already has keeps its row (the pack checks
	 * HasValue first) --- */
	rows = g_ptr_array_new();
	for (i = 0; i < ids->len; i++) {
		const gchar *row;
		const gchar *name;

		row = (const gchar *)g_hash_table_lookup(foes, g_ptr_array_index(ids, i));
		name = strchr(row, ',');
		name = name != NULL ? name + 1 : row;
		while (*name == ' ')
			name++;
		if (!lf_quest_dfu_tables_has(tables, LF_QUEST_DFU_TABLE_FOES, name))
			g_ptr_array_add(rows, (gpointer)row);
	}
	g_ptr_array_add(rows, NULL);
	added = lf_quest_dfu_tables_add_rows(tables, LF_QUEST_DFU_TABLE_FOES,
	                                     (const gchar *const *)rows->pdata, &error);
	if (error != NULL)
		g_warning("enemy expansion: the quest foes table: %s", error->message);
	else if (added > 0)
		g_message("enemy expansion: %u new enemies named in the quest foes table", added);
	return added;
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
