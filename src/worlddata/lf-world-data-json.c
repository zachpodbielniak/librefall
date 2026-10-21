/*
 * lf-world-data-json.c - Daggerfall Unity world-data JSON codec
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The member names, nesting and serialisation rules follow the data
 * classes Daggerfall Unity's World Data Editor writes with FullSerializer
 * (Assets/Scripts/API/DFBlock.cs, DFLocation.cs, DFRegion.cs and
 * Assets/Scripts/Utility/AssetInjection/WorldDataReplacement.cs,
 * BuildingReplacementData), Copyright (C) 2009-2023 Daggerfall Workshop,
 * MIT License; the field-for-field shape was cross-checked against
 * Daggerfall Online's world-data serialiser
 * (src/formats/worldData/worldDataJson.js), Copyright (c) 2026
 * Lattymoy, MIT License.  See docs/licenses.org.
 *
 * Serialisation rules carried over:
 *   - public members only; `internal` ones (raw block bytes, null
 *     values, door tables) are neither written nor expected;
 *   - enums by their C# name (BuildingTypes, LocationTypes, ...); a value
 *     with no name is written as its number, and both spellings are read;
 *   - RmbFldGroundData (RmbGroundDataConverter): Header (8 bytes),
 *     GroundTiles and GroundScenery flattened y-outer, x-inner;
 *   - RdbBlockDesc (RdbBlockDescProcessor): the model reference list is
 *     cut at the first unused entry;
 *   - RdbObject (RdbObjectProcessor): only the resource its Type uses;
 *   - RmbBlock3dObjectRecord: zero scales are left out.
 *
 * The readers are tolerant the way hand-written and YAML files need:
 * numbers may arrive as integers, whole doubles or numeric strings,
 * missing members default to zero, header counts follow the arrays.
 * Anything with the wrong type, out of the field's range or of the
 * wrong size is LF_ERROR_INVALID_DATA naming the file and member path.
 */

#include "librefall.h"
#include "formats/lf-block-private.h"
#include "formats/lf-maps-file-private.h"
#include "worlddata/lf-world-data-json-private.h"
#include "worlddata/lf-world-data-private.h"

#include <yaml-glib.h>

#include <math.h>
#include <string.h>

/* RMB ground scenery: no flat in this cell */
#define SCENERY_NONE (255)

/* ================================================================== */
/* Enum tables (C# names)                                              */
/* ================================================================== */

typedef struct {
	gint64       value;
	const gchar *name;
} NamedValue;

/* DFLocation.BuildingTypes (the byte values a block can hold) */
static const NamedValue building_types[] = {
	{ 0, "Alchemist" }, { 1, "HouseForSale" }, { 2, "Armorer" }, { 3, "Bank" },
	{ 4, "Town4" }, { 5, "Bookseller" }, { 6, "ClothingStore" }, { 7, "FurnitureStore" },
	{ 8, "GemStore" }, { 9, "GeneralStore" }, { 10, "Library" }, { 11, "GuildHall" },
	{ 12, "PawnShop" }, { 13, "WeaponSmith" }, { 14, "Temple" }, { 15, "Tavern" },
	{ 16, "Palace" }, { 17, "House1" }, { 18, "House2" }, { 19, "House3" },
	{ 20, "House4" }, { 21, "House5" }, { 22, "House6" }, { 23, "Town23" },
	{ 24, "Ship" }, { 0x74, "Special1" }, { 0xdf, "Special2" }, { 0xf9, "Special3" },
	{ 0xfa, "Special4" }, { 0, NULL }
};

/* DFRegion.LocationTypes */
static const NamedValue location_types[] = {
	{ 0, "TownCity" }, { 1, "TownHamlet" }, { 2, "TownVillage" }, { 3, "HomeFarms" },
	{ 4, "DungeonLabyrinth" }, { 5, "ReligionTemple" }, { 6, "Tavern" }, { 7, "DungeonKeep" },
	{ 8, "HomeWealthy" }, { 9, "ReligionCult" }, { 10, "DungeonRuin" }, { 11, "HomePoor" },
	{ 12, "Graveyard" }, { 13, "Coven" }, { 14, "HomeYourShips" }, { 0xffff, "None" },
	{ 0, NULL }
};

/* DFRegion.DungeonTypes */
static const NamedValue dungeon_types[] = {
	{ 0, "Crypt" }, { 1, "OrcStronghold" }, { 2, "HumanStronghold" }, { 3, "Prison" },
	{ 4, "DesecratedTemple" }, { 5, "Mine" }, { 6, "NaturalCave" }, { 7, "Coven" },
	{ 8, "VampireHaunt" }, { 9, "Laboratory" }, { 10, "HarpyNest" }, { 11, "RuinedCastle" },
	{ 12, "SpiderNest" }, { 13, "GiantStronghold" }, { 14, "DragonsDen" },
	{ 15, "BarbarianStronghold" }, { 16, "VolcanicCaves" }, { 17, "ScorpionNest" },
	{ 18, "Cemetery" }, { 255, "NoDungeon" }, { 0, NULL }
};

/* DFLocation.ClimateBaseType */
static const NamedValue climate_base_types[] = {
	{ -1, "None" }, { 0, "Desert" }, { 100, "Mountain" }, { 300, "Temperate" },
	{ 400, "Swamp" }, { 0, NULL }
};

/* DFLocation.ClimateTextureSet, the nature members a ClimateSettings holds */
static const NamedValue nature_sets[] = {
	{ 500, "Nature_RainForest" }, { 501, "Nature_SubTropical" }, { 502, "Nature_Swamp" },
	{ 503, "Nature_Desert" }, { 504, "Nature_TemperateWoodland" },
	{ 505, "Nature_TemperateWoodland_Snow" }, { 506, "Nature_WoodlandHills" },
	{ 507, "Nature_WoodlandHills_Snow" }, { 508, "Nature_HauntedWoodlands" },
	{ 509, "Nature_HauntedWoodlands_Snow" }, { 510, "Nature_Mountains" },
	{ 511, "Nature_Mountains_Snow" }, { 0, NULL }
};

/* FactionFile.FactionRaces */
static const NamedValue faction_races[] = {
	{ -1, "None" }, { 0, "Nord" }, { 1, "Khajiit" }, { 2, "Redguard" }, { 3, "Breton" },
	{ 4, "Argonian" }, { 5, "WoodElf" }, { 6, "HighElf" }, { 7, "DarkElf" },
	{ 11, "Skakmat" }, { 17, "Orc" }, { 18, "Vampire" }, { 19, "Fey" }, { 0, NULL }
};

/* DFBlock.BlockTypes */
static const NamedValue block_types[] = {
	{ 0, "Unknown" }, { 1, "Rmb" }, { 2, "Rdb" }, { 3, "Rdi" }, { 0, NULL }
};

/* DFBlock.RdbResourceTypes */
static const NamedValue rdb_resource_types[] = {
	{ 1, "Model" }, { 2, "Light" }, { 3, "Flat" }, { 0, NULL }
};

/* the C# name of @value, or NULL when it has none */
static const gchar *
name_of(
	const NamedValue *table,
	gint64            value
){
	guint i;

	for (i = 0; table[i].name != NULL; i++) {
		if (table[i].value == value)
			return table[i].name;
	}
	return NULL;
}

/* @value by name (ASCII case-insensitive), FALSE when unknown */
static gboolean
value_of(
	const NamedValue *table,
	const gchar      *name,
	gint64           *out
){
	guint i;

	for (i = 0; table[i].name != NULL; i++) {
		if (g_ascii_strcasecmp(table[i].name, name) == 0) {
			*out = table[i].value;
			return TRUE;
		}
	}
	return FALSE;
}

/* ================================================================== */
/* The lenient pass (FullSerializer's grammar)                         */
/* ================================================================== */

/* where a container's scan is (lf_wd_json_repair) */
typedef enum {
	REPAIR_KEY,     /* object: a key or } (after { or ,) */
	REPAIR_COLON,   /* object: the : after a key */
	REPAIR_VALUE,   /* object: a member's value */
	REPAIR_ELEMENT, /* array: an element or ] (after [ or ,) */
	REPAIR_SEP      /* after a complete member or element: , or the close */
} RepairState;

typedef struct {
	gboolean    object;      /* { } rather than [ ] */
	RepairState state;
	gboolean    after_comma; /* the last token at this level was a comma */
	gsize       comma_at;    /* its offset in the output */
} RepairLevel;

/* a character that ends a bare literal (number, true, false, null) */
static gboolean
repair_is_delimiter(gchar c)
{
	return g_ascii_isspace(c) || c == ',' || c == ':' || c == '{' || c == '}' ||
	       c == '[' || c == ']' || c == '"' || c == '/';
}

/*
 * repair_value_start:
 * A value (or key) begins at this level: a comma is inserted when the
 * previous member or element is complete and none followed it (the
 * separator FullSerializer treats as optional).  Returns the state the
 * level is in for this token.
 */
static void
repair_value_start(
	RepairLevel *level,
	GString     *out,
	guint       *inserted
){
	if (level == NULL)
		return;
	if (level->state == REPAIR_SEP) {
		g_string_append_c(out, ',');
		(*inserted)++;
		level->state = level->object ? REPAIR_KEY : REPAIR_ELEMENT;
	}
	level->after_comma = FALSE;
}

/* the value at this level is complete (a key moves on to its colon) */
static void
repair_value_done(RepairLevel *level)
{
	if (level == NULL)
		return;
	if (level->object && level->state == REPAIR_KEY)
		level->state = REPAIR_COLON;
	else
		level->state = REPAIR_SEP;
}

/* documented in lf-world-data-json-private.h */
gchar *
lf_wd_json_repair(
	const gchar *text,
	gsize        length,
	guint       *out_inserted,
	guint       *out_dropped,
	guint       *out_comments
){
	g_autoptr(GString) out = NULL;
	RepairLevel stack[LF_WD_JSON_REPAIR_MAX_DEPTH];
	RepairLevel *level;
	guint depth;
	guint inserted;
	guint dropped;
	guint comments;
	gsize i;

	g_return_val_if_fail(text != NULL, NULL);

	out = g_string_sized_new(length + 64);
	depth = 0;
	inserted = 0;
	dropped = 0;
	comments = 0;
	i = 0;
	while (i < length) {
		gchar c;

		c = text[i];
		level = depth > 0 ? &stack[depth - 1] : NULL;

		/* whitespace is copied */
		if (g_ascii_isspace(c)) {
			g_string_append_c(out, c);
			i++;
			continue;
		}

		/* comments become blanks, their newlines kept */
		if (c == '/' && i + 1 < length && (text[i + 1] == '/' || text[i + 1] == '*')) {
			gboolean block;

			block = text[i + 1] == '*';
			g_string_append(out, "  ");
			i += 2;
			while (i < length) {
				if (!block && text[i] == '\n')
					break;
				if (block && text[i] == '*' && i + 1 < length && text[i + 1] == '/') {
					g_string_append(out, "  ");
					i += 2;
					break;
				}
				if (block && i + 1 >= length)
					return NULL;   /* an unterminated comment */
				g_string_append_c(out, text[i] == '\n' ? '\n' : ' ');
				i++;
			}
			comments++;
			continue;
		}

		switch (c) {
		case '{':
		case '[':
			if (depth >= LF_WD_JSON_REPAIR_MAX_DEPTH)
				return NULL;
			repair_value_start(level, out, &inserted);
			repair_value_done(level);
			stack[depth].object = c == '{';
			stack[depth].state = c == '{' ? REPAIR_KEY : REPAIR_ELEMENT;
			stack[depth].after_comma = FALSE;
			stack[depth].comma_at = 0;
			depth++;
			g_string_append_c(out, c);
			i++;
			break;

		case '}':
		case ']':
			/* a comma right before the close is dropped (blanked) */
			if (level != NULL && level->after_comma &&
			    (level->state == REPAIR_KEY || level->state == REPAIR_ELEMENT)) {
				out->str[level->comma_at] = ' ';
				dropped++;
			}
			if (depth > 0)
				depth--;
			g_string_append_c(out, c);
			i++;
			break;

		case ',':
			if (level != NULL && level->state == REPAIR_SEP) {
				level->state = level->object ? REPAIR_KEY : REPAIR_ELEMENT;
				level->after_comma = TRUE;
				level->comma_at = out->len;
			}
			/* anywhere else it is copied, and json-glib rejects it */
			g_string_append_c(out, c);
			i++;
			break;

		case ':':
			if (level != NULL && level->object && level->state == REPAIR_COLON)
				level->state = REPAIR_VALUE;
			g_string_append_c(out, c);
			i++;
			break;

		case '"': {
			gsize start;

			repair_value_start(level, out, &inserted);
			start = i;
			i++;
			while (i < length && text[i] != '"') {
				if (text[i] == '\\')
					i++;
				i++;
			}
			if (i >= length)
				return NULL;   /* an unterminated string */
			i++;
			g_string_append_len(out, text + start, (gssize)(i - start));
			repair_value_done(level);
			break;
		}

		default: {
			gsize start;

			/* a bare literal: number, true, false, null (json-glib
			 * judges its spelling) */
			repair_value_start(level, out, &inserted);
			start = i;
			while (i < length && !repair_is_delimiter(text[i]))
				i++;
			if (i == start) {
				/* a lone '/' that starts no comment */
				g_string_append_c(out, c);
				i++;
				break;
			}
			g_string_append_len(out, text + start, (gssize)(i - start));
			repair_value_done(level);
			break;
		}
		}
	}

	if (out_inserted != NULL)
		*out_inserted = inserted;
	if (out_dropped != NULL)
		*out_dropped = dropped;
	if (out_comments != NULL)
		*out_comments = comments;
	if (inserted + dropped + comments == 0)
		return NULL;
	return g_string_free((GString *)g_steal_pointer(&out), FALSE);
}

/* ================================================================== */
/* Parsing and printing                                                */
/* ================================================================== */

JsonNode *
lf_wd_json_parse(
	const gchar        *text,
	gssize              length,
	LfWorldDataFormat   format,
	const gchar        *what,
	GError            **error
){
	g_autoptr(GError) local = NULL;
	JsonNode *root;

	g_return_val_if_fail(text != NULL, NULL);

	if (format == LF_WORLD_DATA_FORMAT_YAML) {
		g_autoptr(YamlParser) parser = NULL;
		YamlNode *yaml_root;

		parser = yaml_parser_new();
		if (!yaml_parser_load_from_data(parser, text, length, &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: malformed YAML: %s", what, local->message);
			return NULL;
		}
		yaml_root = yaml_parser_get_root(parser);
		if (yaml_root == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: empty YAML document", what);
			return NULL;
		}
		root = yaml_node_to_json_node(yaml_root);
	} else {
		g_autoptr(JsonParser) parser = NULL;

		parser = json_parser_new();
		if (!json_parser_load_from_data(parser, text, length, &local)) {
			g_autofree gchar *repaired = NULL;
			guint inserted;
			guint dropped;
			guint comments;

			/* strict first; then what FullSerializer also accepts
			 * (missing or trailing commas, comments), logged */
			repaired = lf_wd_json_repair(text, length < 0 ? strlen(text) : (gsize)length,
			                             &inserted, &dropped, &comments);
			if (repaired == NULL || !json_parser_load_from_data(parser, repaired, -1, NULL)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "%s: malformed JSON: %s", what, local->message);
				return NULL;
			}
			g_message("%s: repaired lenient JSON as Daggerfall Unity reads it "
			          "(%u comma(s) inserted, %u trailing comma(s) dropped, %u comment(s))",
			          what, inserted, dropped, comments);
		}
		root = json_parser_get_root(parser);
		if (root == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: empty JSON document", what);
			return NULL;
		}
		root = json_node_copy(root);
	}

	if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: the document is not an object", what);
		if (root != NULL)
			json_node_unref(root);
		return NULL;
	}
	return root;
}

gchar *
lf_wd_json_print(
	JsonNode           *node,
	LfWorldDataFormat   format,
	GError            **error
){
	g_return_val_if_fail(node != NULL, NULL);

	if (format == LF_WORLD_DATA_FORMAT_YAML) {
		g_autoptr(YamlGenerator) generator = NULL;
		g_autoptr(YamlNode) yaml_root = NULL;

		yaml_root = yaml_node_from_json_node(node);
		generator = yaml_generator_new();
		yaml_generator_set_root(generator, yaml_root);
		return yaml_generator_to_data(generator, NULL, error);
	} else {
		g_autoptr(JsonGenerator) generator = NULL;
		gchar *text;
		gchar *with_newline;

		generator = json_generator_new();
		json_generator_set_pretty(generator, TRUE);
		json_generator_set_indent(generator, 4);
		json_generator_set_root(generator, node);
		text = json_generator_to_data(generator, NULL);
		with_newline = g_strconcat(text, "\n", NULL);
		g_free(text);
		return with_newline;
	}
}

/* ================================================================== */
/* Readers                                                             */
/* ================================================================== */

/* the read state: the first failure is kept, later reads are no-ops */
typedef struct {
	const gchar  *what;
	GError      **error;
	gboolean      failed;
} Rd;

static void
rd_fail(
	Rd          *rd,
	const gchar *path,
	const gchar *format,
	...
) G_GNUC_PRINTF(3, 4);

static void
rd_fail(
	Rd          *rd,
	const gchar *path,
	const gchar *format,
	...
){
	g_autofree gchar *message = NULL;
	va_list args;

	if (rd->failed)
		return;
	rd->failed = TRUE;
	va_start(args, format);
	message = g_strdup_vprintf(format, args);
	va_end(args);
	g_set_error(rd->error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s: %s",
	            rd->what, path, message);
}

/* "parent.key" for messages */
static gchar *
sub_path(
	const gchar *parent,
	const gchar *key
){
	if (parent == NULL || parent[0] == '\0')
		return g_strdup(key);
	return g_strdup_printf("%s.%s", parent, key);
}

/* "parent[i]" for messages */
static gchar *
item_path(
	const gchar *parent,
	guint        index
){
	return g_strdup_printf("%s[%u]", parent, index);
}

/* member @key of @o, NULL when absent or JSON null */
static JsonNode *
member(
	JsonObject  *o,
	const gchar *key
){
	JsonNode *node;

	if (o == NULL)
		return NULL;
	node = json_object_get_member(o, key);
	if (node == NULL || JSON_NODE_HOLDS_NULL(node))
		return NULL;
	return node;
}

/*
 * node_int:
 * @node as an integer in [min, max]: an integer, a whole double, a
 * boolean (0/1) or a numeric string.  NULL is @fallback.
 */
static gint64
node_int(
	Rd          *rd,
	JsonNode    *node,
	const gchar *path,
	gint64       min,
	gint64       max,
	gint64       fallback
){
	gint64 value;
	GType type;

	if (rd->failed || node == NULL)
		return fallback;
	if (!JSON_NODE_HOLDS_VALUE(node)) {
		rd_fail(rd, path, "expected a number");
		return fallback;
	}

	type = json_node_get_value_type(node);
	if (type == G_TYPE_INT64) {
		value = json_node_get_int(node);
	} else if (type == G_TYPE_DOUBLE) {
		gdouble d;

		d = json_node_get_double(node);
		if (!isfinite(d) || d != floor(d) || fabs(d) > 9.0e15) {
			rd_fail(rd, path, "%g is not a whole number", d);
			return fallback;
		}
		value = (gint64)d;
	} else if (type == G_TYPE_BOOLEAN) {
		value = json_node_get_boolean(node) ? 1 : 0;
	} else if (type == G_TYPE_STRING) {
		const gchar *text;
		gchar *end;

		text = json_node_get_string(node);
		value = g_ascii_strtoll(text, &end, 10);
		if (text[0] == '\0' || *end != '\0') {
			rd_fail(rd, path, "\"%s\" is not a number", text);
			return fallback;
		}
	} else {
		rd_fail(rd, path, "expected a number");
		return fallback;
	}

	if (value < min || value > max) {
		rd_fail(rd, path, "%" G_GINT64_FORMAT " is outside [%" G_GINT64_FORMAT
		        ", %" G_GINT64_FORMAT "]", value, min, max);
		return fallback;
	}
	return value;
}

static gint64
int_member(
	Rd          *rd,
	JsonObject  *o,
	const gchar *parent,
	const gchar *key,
	gint64       min,
	gint64       max
){
	g_autofree gchar *path = NULL;

	if (rd->failed)
		return 0;
	path = sub_path(parent, key);
	return node_int(rd, member(o, key), path, min, max, 0);
}

/* a float member (scales); absent is 0 */
static gdouble
float_member(
	Rd          *rd,
	JsonObject  *o,
	const gchar *parent,
	const gchar *key
){
	g_autofree gchar *path = NULL;
	JsonNode *node;
	GType type;

	node = member(o, key);
	if (rd->failed || node == NULL)
		return 0.0;
	path = sub_path(parent, key);
	if (!JSON_NODE_HOLDS_VALUE(node)) {
		rd_fail(rd, path, "expected a number");
		return 0.0;
	}
	type = json_node_get_value_type(node);
	if (type == G_TYPE_INT64 || type == G_TYPE_DOUBLE)
		return json_node_get_double(node);
	if (type == G_TYPE_STRING) {
		const gchar *text;
		gchar *end;
		gdouble d;

		text = json_node_get_string(node);
		d = g_ascii_strtod(text, &end);
		if (text[0] != '\0' && *end == '\0' && isfinite(d))
			return d;
	}
	rd_fail(rd, path, "expected a number");
	return 0.0;
}

static gboolean
bool_member(
	Rd          *rd,
	JsonObject  *o,
	const gchar *parent,
	const gchar *key
){
	g_autofree gchar *path = NULL;
	JsonNode *node;

	node = member(o, key);
	if (rd->failed || node == NULL)
		return FALSE;
	if (JSON_NODE_HOLDS_VALUE(node) && json_node_get_value_type(node) == G_TYPE_BOOLEAN)
		return json_node_get_boolean(node);
	path = sub_path(parent, key);
	return node_int(rd, node, path, 0, 1, 0) != 0;
}

/* a string member (numbers are spelled out), NULL when absent */
static gchar *
str_member(
	Rd          *rd,
	JsonObject  *o,
	const gchar *parent,
	const gchar *key
){
	g_autofree gchar *path = NULL;
	JsonNode *node;
	GType type;

	node = member(o, key);
	if (rd->failed || node == NULL)
		return NULL;
	if (JSON_NODE_HOLDS_VALUE(node)) {
		type = json_node_get_value_type(node);
		if (type == G_TYPE_STRING)
			return g_strdup(json_node_get_string(node));
		if (type == G_TYPE_INT64)
			return g_strdup_printf("%" G_GINT64_FORMAT, json_node_get_int(node));
	}
	path = sub_path(parent, key);
	rd_fail(rd, path, "expected a string");
	return NULL;
}

/* an enum member by C# name or by number, in [min, max] */
static gint64
enum_member(
	Rd               *rd,
	JsonObject       *o,
	const gchar      *parent,
	const gchar      *key,
	const NamedValue *table,
	gint64            min,
	gint64            max,
	gint64            fallback
){
	g_autofree gchar *path = NULL;
	JsonNode *node;
	gint64 value;

	node = member(o, key);
	if (rd->failed || node == NULL)
		return fallback;
	path = sub_path(parent, key);
	if (JSON_NODE_HOLDS_VALUE(node) && json_node_get_value_type(node) == G_TYPE_STRING) {
		const gchar *text;
		gchar *end;

		text = json_node_get_string(node);
		if (value_of(table, text, &value)) {
			if (value < min || value > max) {
				rd_fail(rd, path, "%s does not fit this field", text);
				return fallback;
			}
			return value;
		}
		/* a number spelled as a string */
		value = g_ascii_strtoll(text, &end, 10);
		if (text[0] == '\0' || *end != '\0') {
			rd_fail(rd, path, "unknown value \"%s\"", text);
			return fallback;
		}
	}
	return node_int(rd, node, path, min, max, fallback);
}

/* an object member; @required makes absence an error */
static JsonObject *
obj_member(
	Rd          *rd,
	JsonObject  *o,
	const gchar *parent,
	const gchar *key,
	gboolean     required
){
	g_autofree gchar *path = NULL;
	JsonNode *node;

	if (rd->failed)
		return NULL;
	node = member(o, key);
	if (node == NULL) {
		if (required) {
			path = sub_path(parent, key);
			rd_fail(rd, path, "missing");
		}
		return NULL;
	}
	if (!JSON_NODE_HOLDS_OBJECT(node)) {
		path = sub_path(parent, key);
		rd_fail(rd, path, "expected an object");
		return NULL;
	}
	return json_node_get_object(node);
}

/* an array member, NULL when absent */
static JsonArray *
arr_member(
	Rd          *rd,
	JsonObject  *o,
	const gchar *parent,
	const gchar *key
){
	g_autofree gchar *path = NULL;
	JsonNode *node;

	if (rd->failed)
		return NULL;
	node = member(o, key);
	if (node == NULL)
		return NULL;
	if (!JSON_NODE_HOLDS_ARRAY(node)) {
		path = sub_path(parent, key);
		rd_fail(rd, path, "expected an array");
		return NULL;
	}
	return json_node_get_array(node);
}

/* element @i of @a as an object (NULL with a failure otherwise) */
static JsonObject *
arr_object(
	Rd          *rd,
	JsonArray   *a,
	guint        i,
	const gchar *path
){
	JsonNode *node;

	if (rd->failed)
		return NULL;
	node = json_array_get_element(a, i);
	if (node == NULL || !JSON_NODE_HOLDS_OBJECT(node)) {
		rd_fail(rd, path, "expected an object");
		return NULL;
	}
	return json_node_get_object(node);
}

/* an array that must have exactly @n elements, or be absent */
static JsonArray *
sized_array(
	Rd          *rd,
	JsonObject  *o,
	const gchar *parent,
	const gchar *key,
	guint        n
){
	JsonArray *a;

	a = arr_member(rd, o, parent, key);
	if (a != NULL && json_array_get_length(a) != n) {
		g_autofree gchar *path = NULL;

		path = sub_path(parent, key);
		rd_fail(rd, path, "expected %u elements, found %u", n, json_array_get_length(a));
		return NULL;
	}
	return a;
}

/* an array whose length must not exceed @max (a u8 count, 32 slots, ...) */
static JsonArray *
bounded_array(
	Rd          *rd,
	JsonObject  *o,
	const gchar *parent,
	const gchar *key,
	guint        max
){
	JsonArray *a;

	a = arr_member(rd, o, parent, key);
	if (a != NULL && json_array_get_length(a) > max) {
		g_autofree gchar *path = NULL;

		path = sub_path(parent, key);
		rd_fail(rd, path, "%u elements exceed the %u this record holds",
		        json_array_get_length(a), max);
		return NULL;
	}
	return a;
}

/* ================================================================== */
/* Writers                                                             */
/* ================================================================== */

static void
put_int(
	JsonObject  *o,
	const gchar *key,
	gint64       value
){
	json_object_set_int_member(o, key, value);
}

static void
put_str(
	JsonObject  *o,
	const gchar *key,
	const gchar *value
){
	if (value != NULL)
		json_object_set_string_member(o, key, value);
	else
		json_object_set_null_member(o, key);
}

/* an enum by its C# name, or its number when it has none */
static void
put_enum(
	JsonObject       *o,
	const gchar      *key,
	const NamedValue *table,
	gint64            value
){
	const gchar *name;

	name = name_of(table, value);
	if (name != NULL)
		json_object_set_string_member(o, key, name);
	else
		json_object_set_int_member(o, key, value);
}

static JsonNode *
obj_node(JsonObject *o)
{
	JsonNode *node;

	node = json_node_new(JSON_NODE_OBJECT);
	json_node_take_object(node, o);
	return node;
}

static JsonNode *
arr_node(JsonArray *a)
{
	JsonNode *node;

	node = json_node_new(JSON_NODE_ARRAY);
	json_node_take_array(node, a);
	return node;
}

/* a byte array as a JSON array of numbers */
static JsonNode *
bytes_node(
	const guint8 *bytes,
	guint         n
){
	JsonArray *a;
	guint i;

	a = json_array_sized_new(n);
	for (i = 0; i < n; i++)
		json_array_add_int_element(a, bytes[i]);
	return arr_node(a);
}

/* ================================================================== */
/* RMB records                                                         */
/* ================================================================== */

/* RmbBlock3dObjectRecord */
static JsonNode *
model_to_json(const LfRmbModelRecord *m)
{
	JsonObject *o;
	gchar id[16];

	o = json_object_new();
	g_snprintf(id, sizeof(id), "%u", m->model_id_num);
	put_str(o, "ModelId", id);
	put_int(o, "ModelIdNum", m->model_id_num);
	put_int(o, "ObjectType", m->object_type);
	put_int(o, "XPos", m->x_pos);
	put_int(o, "YPos", m->y_pos);
	put_int(o, "ZPos", m->z_pos);
	/* RmbBlock3dObjectRecordProcessor drops zero scales */
	if (m->x_scale != 0.0f)
		json_object_set_double_member(o, "XScale", m->x_scale);
	if (m->y_scale != 0.0f)
		json_object_set_double_member(o, "YScale", m->y_scale);
	if (m->z_scale != 0.0f)
		json_object_set_double_member(o, "ZScale", m->z_scale);
	put_int(o, "XRotation", m->x_rotation);
	put_int(o, "YRotation", m->y_rotation);
	put_int(o, "ZRotation", m->z_rotation);
	return obj_node(o);
}

static void
model_from_json(
	Rd               *rd,
	JsonObject       *o,
	const gchar      *path,
	LfRmbModelRecord *m
){
	g_autofree gchar *id = NULL;

	memset(m, 0, sizeof(*m));
	if (json_object_has_member(o, "ModelIdNum")) {
		m->model_id_num = (guint32)int_member(rd, o, path, "ModelIdNum", 0, G_MAXUINT32);
	} else {
		/* a hand-written record may give only the string id */
		id = str_member(rd, o, path, "ModelId");
		if (id != NULL) {
			JsonNode *node;
			g_autofree gchar *sub = NULL;

			node = json_node_new(JSON_NODE_VALUE);
			json_node_set_string(node, id);
			sub = sub_path(path, "ModelId");
			m->model_id_num = (guint32)node_int(rd, node, sub, 0, G_MAXUINT32, 0);
			json_node_unref(node);
		}
	}
	m->object_type = (guint8)int_member(rd, o, path, "ObjectType", 0, G_MAXUINT8);
	m->x_pos = (gint32)int_member(rd, o, path, "XPos", G_MININT32, G_MAXINT32);
	m->y_pos = (gint32)int_member(rd, o, path, "YPos", G_MININT32, G_MAXINT32);
	m->z_pos = (gint32)int_member(rd, o, path, "ZPos", G_MININT32, G_MAXINT32);
	m->x_scale = (gfloat)float_member(rd, o, path, "XScale");
	m->y_scale = (gfloat)float_member(rd, o, path, "YScale");
	m->z_scale = (gfloat)float_member(rd, o, path, "ZScale");
	m->x_rotation = (gint16)int_member(rd, o, path, "XRotation", G_MININT16, G_MAXINT16);
	m->y_rotation = (gint16)int_member(rd, o, path, "YRotation", G_MININT16, G_MAXINT16);
	m->z_rotation = (gint16)int_member(rd, o, path, "ZRotation", G_MININT16, G_MAXINT16);
	/* the classic record repeats the position in its first triple */
	m->x_pos1 = m->x_pos;
	m->y_pos1 = m->y_pos;
	m->z_pos1 = m->z_pos;
}

/* the classic texture word (archive << 7 | record), 0 for a custom
 * archive or record it cannot hold */
static guint16
texture_word(
	gint archive,
	gint record
){
	if (archive < 0 || archive > 511 || record < 0 || record > 127)
		return 0;
	return (guint16)((archive << 7) | record);
}

/* RmbBlockFlatObjectRecord and RmbBlockPeopleRecord share a shape */
static JsonNode *
flat_fields_to_json(
	gint64  position,
	gint32  x,
	gint32  y,
	gint32  z,
	gint    archive,
	gint    record,
	gint16  faction,
	guint8  flags
){
	JsonObject *o;

	o = json_object_new();
	put_int(o, "Position", position);
	put_int(o, "XPos", x);
	put_int(o, "YPos", y);
	put_int(o, "ZPos", z);
	put_int(o, "TextureArchive", archive);
	put_int(o, "TextureRecord", record);
	put_int(o, "FactionID", faction);
	put_int(o, "Flags", flags);
	return obj_node(o);
}

static void
flat_from_json(
	Rd              *rd,
	JsonObject      *o,
	const gchar     *path,
	LfRmbFlatRecord *f
){
	memset(f, 0, sizeof(*f));
	f->position = int_member(rd, o, path, "Position", G_MININT64, G_MAXINT64);
	f->x_pos = (gint32)int_member(rd, o, path, "XPos", G_MININT32, G_MAXINT32);
	f->y_pos = (gint32)int_member(rd, o, path, "YPos", G_MININT32, G_MAXINT32);
	f->z_pos = (gint32)int_member(rd, o, path, "ZPos", G_MININT32, G_MAXINT32);
	/* custom archives past the classic 9 bits are images a mod ships
	 * (Textures/<archive>_<record>-<frame>.png); the classic word only
	 * holds 9 bits of archive and 7 of record */
	f->texture_archive = (gint)int_member(rd, o, path, "TextureArchive", 0, LF_RMB_MAX_TEXTURE_ARCHIVE);
	f->texture_record = (gint)int_member(rd, o, path, "TextureRecord", 0, LF_RMB_MAX_TEXTURE_RECORD);
	f->texture_bitfield = texture_word(f->texture_archive, f->texture_record);
	f->faction_id = (gint16)int_member(rd, o, path, "FactionID", G_MININT16, G_MAXINT16);
	f->flags = (guint8)int_member(rd, o, path, "Flags", 0, G_MAXUINT8);
}

static JsonNode *
door_to_json(const LfRmbDoorRecord *d)
{
	JsonObject *o;

	o = json_object_new();
	put_int(o, "Position", d->position);
	put_int(o, "XPos", d->x_pos);
	put_int(o, "YPos", d->y_pos);
	put_int(o, "ZPos", d->z_pos);
	put_int(o, "YRotation", d->y_rotation);
	put_int(o, "OpenRotation", d->open_rotation);
	put_int(o, "DoorModelIndex", d->door_model_index);
	return obj_node(o);
}

static void
door_from_json(
	Rd              *rd,
	JsonObject      *o,
	const gchar     *path,
	LfRmbDoorRecord *d
){
	memset(d, 0, sizeof(*d));
	d->position = (gint32)int_member(rd, o, path, "Position", G_MININT32, G_MAXINT32);
	d->x_pos = (gint32)int_member(rd, o, path, "XPos", G_MININT32, G_MAXINT32);
	d->y_pos = (gint32)int_member(rd, o, path, "YPos", G_MININT32, G_MAXINT32);
	d->z_pos = (gint32)int_member(rd, o, path, "ZPos", G_MININT32, G_MAXINT32);
	d->y_rotation = (gint16)int_member(rd, o, path, "YRotation", G_MININT16, G_MAXINT16);
	d->open_rotation = (gint16)int_member(rd, o, path, "OpenRotation", G_MININT16, G_MAXINT16);
	d->door_model_index = (guint8)int_member(rd, o, path, "DoorModelIndex", 0, G_MAXUINT8);
}

/* RmbBlockData: the header's five counts and the five arrays */
static JsonNode *
part_to_json(const RmbPart *p)
{
	JsonObject *o;
	JsonObject *h;
	JsonArray *a;
	guint i;

	o = json_object_new();
	h = json_object_new();
	put_int(h, "Num3dObjectRecords", p->models->len);
	put_int(h, "NumFlatObjectRecords", p->flats->len);
	put_int(h, "NumSection3Records", p->section3->len);
	put_int(h, "NumPeopleRecords", p->people->len);
	put_int(h, "NumDoorRecords", p->doors->len);
	json_object_set_member(o, "Header", obj_node(h));

	a = json_array_new();
	for (i = 0; i < p->models->len; i++)
		json_array_add_element(a, model_to_json(&g_array_index(p->models, LfRmbModelRecord, i)));
	json_object_set_member(o, "Block3dObjectRecords", arr_node(a));

	a = json_array_new();
	for (i = 0; i < p->flats->len; i++) {
		const LfRmbFlatRecord *f;

		f = &g_array_index(p->flats, LfRmbFlatRecord, i);
		json_array_add_element(a, flat_fields_to_json(f->position, f->x_pos, f->y_pos, f->z_pos,
		                                              f->texture_archive, f->texture_record,
		                                              f->faction_id, f->flags));
	}
	json_object_set_member(o, "BlockFlatObjectRecords", arr_node(a));

	a = json_array_new();
	for (i = 0; i < p->section3->len; i++) {
		const LfRmbSection3Record *s;
		JsonObject *so;

		s = &g_array_index(p->section3, LfRmbSection3Record, i);
		so = json_object_new();
		put_int(so, "XPos", s->x_pos);
		put_int(so, "YPos", s->y_pos);
		put_int(so, "ZPos", s->z_pos);
		json_array_add_element(a, obj_node(so));
	}
	json_object_set_member(o, "BlockSection3Records", arr_node(a));

	a = json_array_new();
	for (i = 0; i < p->people->len; i++) {
		const LfRmbPeopleRecord *f;

		f = &g_array_index(p->people, LfRmbPeopleRecord, i);
		json_array_add_element(a, flat_fields_to_json(f->position, f->x_pos, f->y_pos, f->z_pos,
		                                              f->texture_archive, f->texture_record,
		                                              f->faction_id, f->flags));
	}
	json_object_set_member(o, "BlockPeopleRecords", arr_node(a));

	a = json_array_new();
	for (i = 0; i < p->doors->len; i++)
		json_array_add_element(a, door_to_json(&g_array_index(p->doors, LfRmbDoorRecord, i)));
	json_object_set_member(o, "BlockDoorRecords", arr_node(a));

	return obj_node(o);
}

/*
 * part_from_json:
 * Fills @p (empty arrays) and @header from an RmbBlockData object.  The
 * header counts are taken from the arrays, which is what every reader
 * iterates.  Daggerfall Unity keeps the records in plain arrays (only
 * the classic binary record stores byte counts), so a list may hold up
 * to LF_RMB_MAX_RECORDS.
 */
static void
part_from_json(
	Rd               *rd,
	JsonObject       *o,
	const gchar      *path,
	RmbPart          *p,
	LfRmbBlockHeader *header
){
	g_autofree gchar *ap = NULL;
	JsonArray *a;
	guint i;
	guint n;

	memset(header, 0, sizeof(*header));
	if (o == NULL)
		return;

	/* models */
	a = bounded_array(rd, o, path, "Block3dObjectRecords", LF_RMB_MAX_RECORDS);
	n = a != NULL ? json_array_get_length(a) : 0;
	g_free(ap);
	ap = sub_path(path, "Block3dObjectRecords");
	for (i = 0; i < n && !rd->failed; i++) {
		g_autofree gchar *ip = NULL;
		LfRmbModelRecord m;

		ip = item_path(ap, i);
		model_from_json(rd, arr_object(rd, a, i, ip), ip, &m);
		g_array_append_val(p->models, m);
	}
	header->num_3d_object_records = (guint16)n;

	/* flats */
	a = bounded_array(rd, o, path, "BlockFlatObjectRecords", LF_RMB_MAX_RECORDS);
	n = a != NULL ? json_array_get_length(a) : 0;
	g_free(ap);
	ap = sub_path(path, "BlockFlatObjectRecords");
	for (i = 0; i < n && !rd->failed; i++) {
		g_autofree gchar *ip = NULL;
		LfRmbFlatRecord f;

		ip = item_path(ap, i);
		flat_from_json(rd, arr_object(rd, a, i, ip), ip, &f);
		g_array_append_val(p->flats, f);
	}
	header->num_flat_object_records = (guint16)n;

	/* section 3 */
	a = bounded_array(rd, o, path, "BlockSection3Records", LF_RMB_MAX_RECORDS);
	n = a != NULL ? json_array_get_length(a) : 0;
	g_free(ap);
	ap = sub_path(path, "BlockSection3Records");
	for (i = 0; i < n && !rd->failed; i++) {
		g_autofree gchar *ip = NULL;
		JsonObject *so;
		LfRmbSection3Record s;

		ip = item_path(ap, i);
		so = arr_object(rd, a, i, ip);
		memset(&s, 0, sizeof(s));
		s.x_pos = (gint32)int_member(rd, so, ip, "XPos", G_MININT32, G_MAXINT32);
		s.y_pos = (gint32)int_member(rd, so, ip, "YPos", G_MININT32, G_MAXINT32);
		s.z_pos = (gint32)int_member(rd, so, ip, "ZPos", G_MININT32, G_MAXINT32);
		g_array_append_val(p->section3, s);
	}
	header->num_section3_records = (guint16)n;

	/* people (the flat shape) */
	a = bounded_array(rd, o, path, "BlockPeopleRecords", LF_RMB_MAX_RECORDS);
	n = a != NULL ? json_array_get_length(a) : 0;
	g_free(ap);
	ap = sub_path(path, "BlockPeopleRecords");
	for (i = 0; i < n && !rd->failed; i++) {
		g_autofree gchar *ip = NULL;
		LfRmbFlatRecord f;
		LfRmbPeopleRecord person;

		ip = item_path(ap, i);
		flat_from_json(rd, arr_object(rd, a, i, ip), ip, &f);
		memset(&person, 0, sizeof(person));
		person.position = f.position;
		person.x_pos = f.x_pos;
		person.y_pos = f.y_pos;
		person.z_pos = f.z_pos;
		person.texture_bitfield = f.texture_bitfield;
		person.texture_archive = f.texture_archive;
		person.texture_record = f.texture_record;
		person.faction_id = f.faction_id;
		person.flags = f.flags;
		g_array_append_val(p->people, person);
	}
	header->num_people_records = (guint16)n;

	/* doors */
	a = bounded_array(rd, o, path, "BlockDoorRecords", LF_RMB_MAX_RECORDS);
	n = a != NULL ? json_array_get_length(a) : 0;
	g_free(ap);
	ap = sub_path(path, "BlockDoorRecords");
	for (i = 0; i < n && !rd->failed; i++) {
		g_autofree gchar *ip = NULL;
		LfRmbDoorRecord d;

		ip = item_path(ap, i);
		door_from_json(rd, arr_object(rd, a, i, ip), ip, &d);
		g_array_append_val(p->doors, d);
	}
	header->num_door_records = (guint16)n;
}

/* RmbSubRecord */
static JsonNode *
subrecord_to_json(
	LfRmbBlock *block,
	guint       i
){
	const LfRmbSubRecord *s;
	JsonObject *o;

	s = &g_array_index(block->subrecords, LfRmbSubRecord, i);
	o = json_object_new();
	put_int(o, "XPos", s->x_pos);
	put_int(o, "ZPos", s->z_pos);
	put_int(o, "YRotation", s->y_rotation);
	json_object_set_member(o, "Exterior", part_to_json(&block->parts[2 * i]));
	json_object_set_member(o, "Interior", part_to_json(&block->parts[2 * i + 1]));
	return obj_node(o);
}

static void
subrecord_from_json(
	Rd          *rd,
	JsonObject  *o,
	const gchar *path,
	LfRmbBlock  *block,
	guint        i
){
	g_autofree gchar *ext = NULL;
	g_autofree gchar *in = NULL;
	LfRmbSubRecord *s;

	s = &g_array_index(block->subrecords, LfRmbSubRecord, i);
	s->x_pos = (gint32)int_member(rd, o, path, "XPos", G_MININT32, G_MAXINT32);
	s->z_pos = (gint32)int_member(rd, o, path, "ZPos", G_MININT32, G_MAXINT32);
	s->y_rotation = (gint32)int_member(rd, o, path, "YRotation", G_MININT32, G_MAXINT32);
	ext = sub_path(path, "Exterior");
	in = sub_path(path, "Interior");
	part_from_json(rd, obj_member(rd, o, path, "Exterior", FALSE), ext,
	               &block->parts[2 * i], &s->exterior_header);
	part_from_json(rd, obj_member(rd, o, path, "Interior", FALSE), in,
	               &block->parts[2 * i + 1], &s->interior_header);
}

/* DFLocation.BuildingData (the block's and the location's list) */
static JsonNode *
building_data_to_json(
	guint16 name_seed,
	guint16 faction_id,
	gint16  sector,
	guint16 location_id,
	guint8  building_type,
	guint8  quality
){
	JsonObject *o;

	o = json_object_new();
	put_int(o, "NameSeed", name_seed);
	put_int(o, "FactionId", faction_id);
	put_int(o, "Sector", sector);
	put_int(o, "LocationId", location_id);
	put_enum(o, "BuildingType", building_types, building_type);
	put_int(o, "Quality", quality);
	return obj_node(o);
}

static void
building_data_from_json(
	Rd                *rd,
	JsonObject        *o,
	const gchar       *path,
	LfRmbBuildingData *bd
){
	memset(bd, 0, sizeof(*bd));
	bd->name_seed = (guint16)int_member(rd, o, path, "NameSeed", 0, G_MAXUINT16);
	bd->faction_id = (guint16)int_member(rd, o, path, "FactionId", 0, G_MAXUINT16);
	bd->sector = (gint16)int_member(rd, o, path, "Sector", G_MININT16, G_MAXINT16);
	bd->location_id = (guint16)int_member(rd, o, path, "LocationId", 0, G_MAXUINT16);
	bd->building_type = (guint8)enum_member(rd, o, path, "BuildingType", building_types,
	                                        0, G_MAXUINT8, 0);
	bd->quality = (guint8)int_member(rd, o, path, "Quality", 0, G_MAXUINT8);
}

JsonNode *
lf_wd_rmb_to_json(
	LfRmbBlock *block,
	gint        index
){
	JsonObject *top;
	JsonObject *rmb;
	JsonObject *fld;
	JsonObject *ground;
	JsonObject *rdb;
	JsonObject *rdi;
	JsonArray *a;
	guint n;
	guint i;

	g_return_val_if_fail(block != NULL, NULL);

	top = json_object_new();
	put_int(top, "Position", 0);
	put_int(top, "Index", index);
	put_str(top, "Name", block->name);
	put_str(top, "Type", "Rmb");

	/* FldHeader */
	n = block->subrecords->len;
	fld = json_object_new();
	put_int(fld, "NumBlockDataRecords", n);
	put_int(fld, "NumMisc3dObjectRecords", block->misc_models->len);
	put_int(fld, "NumMiscFlatObjectRecords", block->misc_flats->len);

	a = json_array_new();
	for (i = 0; i < LF_RMB_MAX_SUBRECORDS; i++) {
		JsonObject *p;

		p = json_object_new();
		put_int(p, "XPos", block->block_positions[i].x_pos);
		put_int(p, "ZPos", block->block_positions[i].z_pos);
		put_int(p, "YRotation", block->block_positions[i].y_rotation);
		json_array_add_element(a, obj_node(p));
	}
	json_object_set_member(fld, "BlockPositions", arr_node(a));

	a = json_array_new();
	for (i = 0; i < LF_RMB_MAX_SUBRECORDS; i++) {
		const LfRmbBuildingData *bd;

		bd = &block->building_data[i];
		json_array_add_element(a, building_data_to_json(bd->name_seed, bd->faction_id, bd->sector,
		                                                 bd->location_id, bd->building_type,
		                                                 bd->quality));
	}
	json_object_set_member(fld, "BuildingDataList", arr_node(a));

	a = json_array_new();
	for (i = 0; i < LF_RMB_MAX_SUBRECORDS; i++)
		json_array_add_int_element(a, block->block_data_sizes[i]);
	json_object_set_member(fld, "BlockDataSizes", arr_node(a));

	/* RmbGroundDataConverter: y-outer, x-inner, scenery by record only */
	ground = json_object_new();
	json_object_set_member(ground, "Header", bytes_node(block->ground_header, LF_RMB_GROUND_HEADER_SIZE));
	a = json_array_sized_new(RMB_TILE_COUNT);
	for (i = 0; i < RMB_TILE_COUNT; i++) {
		JsonObject *t;

		t = json_object_new();
		put_int(t, "TileBitfield", block->ground_tiles[i].tile_bitfield);
		put_int(t, "TextureRecord", block->ground_tiles[i].texture_record);
		json_object_set_boolean_member(t, "IsRotated", block->ground_tiles[i].is_rotated);
		json_object_set_boolean_member(t, "IsFlipped", block->ground_tiles[i].is_flipped);
		json_array_add_element(a, obj_node(t));
	}
	json_object_set_member(ground, "GroundTiles", arr_node(a));
	a = json_array_sized_new(RMB_TILE_COUNT);
	for (i = 0; i < RMB_TILE_COUNT; i++) {
		JsonObject *t;

		t = json_object_new();
		put_int(t, "TextureRecord", block->ground_scenery[i].texture_record);
		json_array_add_element(a, obj_node(t));
	}
	json_object_set_member(ground, "GroundScenery", arr_node(a));
	json_object_set_member(fld, "GroundData", obj_node(ground));

	json_object_set_member(fld, "AutoMapData", bytes_node(block->automap, RMB_AUTOMAP_BYTES));
	put_str(fld, "Name", block->fld_name);
	a = json_array_new();
	for (i = 0; i < LF_RMB_MAX_SUBRECORDS; i++) {
		if (block->other_names[i] != NULL)
			json_array_add_string_element(a, block->other_names[i]);
		else
			json_array_add_string_element(a, "");
	}
	json_object_set_member(fld, "OtherNames", arr_node(a));

	rmb = json_object_new();
	json_object_set_member(rmb, "FldHeader", obj_node(fld));

	a = json_array_new();
	for (i = 0; i < n; i++)
		json_array_add_element(a, subrecord_to_json(block, i));
	json_object_set_member(rmb, "SubRecords", arr_node(a));

	a = json_array_new();
	for (i = 0; i < block->misc_models->len; i++)
		json_array_add_element(a, model_to_json(&g_array_index(block->misc_models, LfRmbModelRecord, i)));
	json_object_set_member(rmb, "Misc3dObjectRecords", arr_node(a));

	a = json_array_new();
	for (i = 0; i < block->misc_flats->len; i++) {
		const LfRmbFlatRecord *f;

		f = &g_array_index(block->misc_flats, LfRmbFlatRecord, i);
		json_array_add_element(a, flat_fields_to_json(f->position, f->x_pos, f->y_pos, f->z_pos,
		                                              f->texture_archive, f->texture_record,
		                                              f->faction_id, f->flags));
	}
	json_object_set_member(rmb, "MiscFlatObjectRecords", arr_node(a));
	json_object_set_member(top, "RmbBlock", obj_node(rmb));

	/* the RDB and RDI members of an RMB block are their defaults */
	rdb = json_object_new();
	json_object_set_null_member(rdb, "ModelReferenceList");
	json_object_set_null_member(rdb, "ObjectRootList");
	json_object_set_member(top, "RdbBlock", obj_node(rdb));
	rdi = json_object_new();
	json_object_set_null_member(rdi, "Data");
	json_object_set_member(top, "RdiBlock", obj_node(rdi));

	return obj_node(top);
}

LfBlockType
lf_wd_block_type_of(
	JsonNode    *node,
	const gchar *name
){
	JsonNode *type;

	if (node != NULL && JSON_NODE_HOLDS_OBJECT(node)) {
		type = member(json_node_get_object(node), "Type");
		if (type != NULL && JSON_NODE_HOLDS_VALUE(type)) {
			gint64 value;

			value = -1;
			if (json_node_get_value_type(type) == G_TYPE_STRING) {
				if (!value_of(block_types, json_node_get_string(type), &value))
					value = -1;
			} else if (json_node_get_value_type(type) == G_TYPE_INT64) {
				value = json_node_get_int(type);
			}
			if (value == LF_BLOCK_TYPE_RMB || value == LF_BLOCK_TYPE_RDB)
				return (LfBlockType)value;
		}
	}
	return name != NULL ? lf_block_type_from_name(name) : LF_BLOCK_TYPE_UNKNOWN;
}

/*
 * rmb_fill_from_json:
 * Fills an empty block from an RmbBlock object (@rmb), the shape shared
 * by whole-block files and nothing else.
 */
static void
rmb_fill_from_json(
	Rd          *rd,
	JsonObject  *rmb,
	LfRmbBlock  *block
){
	JsonObject *fld;
	JsonObject *ground;
	JsonArray *a;
	guint n;
	guint i;

	fld = obj_member(rd, rmb, "RmbBlock", "FldHeader", TRUE);

	/* subrecords first: their count sizes the tables below */
	a = bounded_array(rd, rmb, "RmbBlock", "SubRecords", LF_RMB_MAX_SUBRECORDS);
	n = a != NULL ? json_array_get_length(a) : 0;
	if (rd->failed)
		return;
	lf_rmb_block_set_subrecord_count(block, n);
	block->num_block_data_records = (guint8)n;
	for (i = 0; i < n && !rd->failed; i++) {
		g_autofree gchar *ip = NULL;

		ip = item_path("RmbBlock.SubRecords", i);
		subrecord_from_json(rd, arr_object(rd, a, i, ip), ip, block, i);
	}

	/* block positions (the slots past the subrecords stay zero) */
	a = bounded_array(rd, fld, "RmbBlock.FldHeader", "BlockPositions", LF_RMB_MAX_SUBRECORDS);
	for (i = 0; a != NULL && i < json_array_get_length(a) && !rd->failed; i++) {
		g_autofree gchar *ip = NULL;
		JsonObject *p;

		ip = item_path("RmbBlock.FldHeader.BlockPositions", i);
		p = arr_object(rd, a, i, ip);
		block->block_positions[i].x_pos = (gint32)int_member(rd, p, ip, "XPos", G_MININT32, G_MAXINT32);
		block->block_positions[i].z_pos = (gint32)int_member(rd, p, ip, "ZPos", G_MININT32, G_MAXINT32);
		block->block_positions[i].y_rotation = (gint32)int_member(rd, p, ip, "YRotation",
		                                                          G_MININT32, G_MAXINT32);
	}

	a = bounded_array(rd, fld, "RmbBlock.FldHeader", "BuildingDataList", LF_RMB_MAX_SUBRECORDS);
	for (i = 0; a != NULL && i < json_array_get_length(a) && !rd->failed; i++) {
		g_autofree gchar *ip = NULL;

		ip = item_path("RmbBlock.FldHeader.BuildingDataList", i);
		building_data_from_json(rd, arr_object(rd, a, i, ip), ip, &block->building_data[i]);
	}

	a = bounded_array(rd, fld, "RmbBlock.FldHeader", "BlockDataSizes", LF_RMB_MAX_SUBRECORDS);
	for (i = 0; a != NULL && i < json_array_get_length(a) && !rd->failed; i++) {
		g_autofree gchar *ip = NULL;

		ip = item_path("RmbBlock.FldHeader.BlockDataSizes", i);
		block->block_data_sizes[i] = (gint32)node_int(rd, json_array_get_element(a, i), ip,
		                                              G_MININT32, G_MAXINT32, 0);
	}

	/* ground: absent means bare (record 0) ground and no scenery */
	for (i = 0; i < RMB_TILE_COUNT; i++) {
		block->ground_scenery[i].tile_bitfield = SCENERY_NONE;
		block->ground_scenery[i].texture_record = -1;
	}
	ground = obj_member(rd, fld, "RmbBlock.FldHeader", "GroundData", FALSE);
	if (ground != NULL) {
		a = sized_array(rd, ground, "RmbBlock.FldHeader.GroundData", "Header", LF_RMB_GROUND_HEADER_SIZE);
		for (i = 0; a != NULL && i < LF_RMB_GROUND_HEADER_SIZE && !rd->failed; i++) {
			g_autofree gchar *ip = NULL;

			ip = item_path("RmbBlock.FldHeader.GroundData.Header", i);
			block->ground_header[i] = (guint8)node_int(rd, json_array_get_element(a, i), ip,
			                                           0, G_MAXUINT8, 0);
		}

		a = sized_array(rd, ground, "RmbBlock.FldHeader.GroundData", "GroundTiles", RMB_TILE_COUNT);
		for (i = 0; a != NULL && i < RMB_TILE_COUNT && !rd->failed; i++) {
			g_autofree gchar *ip = NULL;
			LfRmbGroundTile *tile;
			JsonObject *t;

			ip = item_path("RmbBlock.FldHeader.GroundData.GroundTiles", i);
			t = arr_object(rd, a, i, ip);
			tile = &block->ground_tiles[i];
			/* the record and the two flags are what the bitfield packs */
			tile->texture_record = (gint32)int_member(rd, t, ip, "TextureRecord", 0, 0x3f);
			tile->is_rotated = bool_member(rd, t, ip, "IsRotated");
			tile->is_flipped = bool_member(rd, t, ip, "IsFlipped");
			tile->tile_bitfield = (guint8)(tile->texture_record |
			                               (tile->is_rotated ? 0x40 : 0) |
			                               (tile->is_flipped ? 0x80 : 0));
		}

		a = sized_array(rd, ground, "RmbBlock.FldHeader.GroundData", "GroundScenery", RMB_TILE_COUNT);
		for (i = 0; a != NULL && i < RMB_TILE_COUNT && !rd->failed; i++) {
			g_autofree gchar *ip = NULL;
			LfRmbGroundScenery *cell;
			JsonObject *t;

			ip = item_path("RmbBlock.FldHeader.GroundData.GroundScenery", i);
			t = arr_object(rd, a, i, ip);
			cell = &block->ground_scenery[i];
			/* record r is stored as (r + 1) * 4; -1 is no scenery */
			cell->texture_record = (gint32)int_member(rd, t, ip, "TextureRecord", -1, 62);
			cell->unknown1 = 0;
			cell->tile_bitfield = cell->texture_record < 0 ? SCENERY_NONE
			                      : (guint8)((cell->texture_record + 1) * 4);
		}
	}

	a = sized_array(rd, fld, "RmbBlock.FldHeader", "AutoMapData", RMB_AUTOMAP_BYTES);
	for (i = 0; a != NULL && i < RMB_AUTOMAP_BYTES && !rd->failed; i++) {
		g_autofree gchar *ip = NULL;

		ip = item_path("RmbBlock.FldHeader.AutoMapData", i);
		block->automap[i] = (guint8)node_int(rd, json_array_get_element(a, i), ip, 0, G_MAXUINT8, 0);
	}

	block->fld_name = str_member(rd, fld, "RmbBlock.FldHeader", "Name");
	a = bounded_array(rd, fld, "RmbBlock.FldHeader", "OtherNames", LF_RMB_MAX_SUBRECORDS);
	for (i = 0; a != NULL && i < json_array_get_length(a) && !rd->failed; i++) {
		JsonNode *node;

		node = json_array_get_element(a, i);
		if (node != NULL && JSON_NODE_HOLDS_VALUE(node) &&
		    json_node_get_value_type(node) == G_TYPE_STRING) {
			block->other_names[i] = g_strdup(json_node_get_string(node));
		} else if (node != NULL && !JSON_NODE_HOLDS_NULL(node)) {
			g_autofree gchar *ip = NULL;

			ip = item_path("RmbBlock.FldHeader.OtherNames", i);
			rd_fail(rd, ip, "expected a string");
		}
	}

	/* the block-level records */
	a = bounded_array(rd, rmb, "RmbBlock", "Misc3dObjectRecords", LF_RMB_MAX_RECORDS);
	n = a != NULL ? json_array_get_length(a) : 0;
	for (i = 0; i < n && !rd->failed; i++) {
		g_autofree gchar *ip = NULL;
		LfRmbModelRecord m;

		ip = item_path("RmbBlock.Misc3dObjectRecords", i);
		model_from_json(rd, arr_object(rd, a, i, ip), ip, &m);
		g_array_append_val(block->misc_models, m);
	}
	block->num_misc_3d_object_records = (guint16)block->misc_models->len;

	a = bounded_array(rd, rmb, "RmbBlock", "MiscFlatObjectRecords", LF_RMB_MAX_RECORDS);
	n = a != NULL ? json_array_get_length(a) : 0;
	for (i = 0; i < n && !rd->failed; i++) {
		g_autofree gchar *ip = NULL;
		LfRmbFlatRecord f;

		ip = item_path("RmbBlock.MiscFlatObjectRecords", i);
		flat_from_json(rd, arr_object(rd, a, i, ip), ip, &f);
		g_array_append_val(block->misc_flats, f);
	}
	block->num_misc_flat_object_records = (guint16)block->misc_flats->len;
}

LfRmbBlock *
lf_wd_rmb_from_json(
	JsonNode     *node,
	const gchar  *name,
	const gchar  *what,
	GError      **error
){
	g_autoptr(LfRmbBlock) block = NULL;
	JsonObject *top;
	JsonObject *rmb;
	Rd rd;

	g_return_val_if_fail(node != NULL, NULL);

	rd.what = what;
	rd.error = error;
	rd.failed = FALSE;
	if (!JSON_NODE_HOLDS_OBJECT(node)) {
		rd_fail(&rd, "(root)", "expected an object");
		return NULL;
	}
	top = json_node_get_object(node);
	rmb = obj_member(&rd, top, NULL, "RmbBlock", TRUE);
	if (rd.failed)
		return NULL;

	block = lf_rmb_block_new_empty(name);
	rmb_fill_from_json(&rd, rmb, block);
	if (rd.failed)
		return NULL;
	return (LfRmbBlock *)g_steal_pointer(&block);
}

/* ================================================================== */
/* RDB records                                                         */
/* ================================================================== */

/* TRUE for a model reference DFU cuts the list at (no ASCII description) */
static gboolean
reference_unused(const LfRdbModelReference *ref)
{
	guint i;

	for (i = 0; i < 3 && ref->description[i] != '\0'; i++) {
		if ((guchar)ref->description[i] >= 0x80)
			return TRUE;
	}
	return FALSE;
}

static JsonNode *
rdb_object_to_json(const LfRdbObject *obj)
{
	JsonObject *o;
	JsonObject *res;
	JsonObject *r;

	o = json_object_new();
	put_int(o, "Position", obj->position);
	put_int(o, "Index", obj->index);
	put_int(o, "XPos", obj->x_pos);
	put_int(o, "YPos", obj->y_pos);
	put_int(o, "ZPos", obj->z_pos);
	put_enum(o, "Type", rdb_resource_types, obj->type);

	/* RdbObjectProcessor: only the resource the type uses */
	res = json_object_new();
	if (obj->type == LF_RDB_RESOURCE_TYPE_MODEL) {
		const LfRdbModelResource *m;
		const LfRdbActionResource *act;
		JsonObject *ao;

		m = &obj->resources.model_resource;
		act = &m->action_resource;
		r = json_object_new();
		put_int(r, "XRotation", m->x_rotation);
		put_int(r, "YRotation", m->y_rotation);
		put_int(r, "ZRotation", m->z_rotation);
		put_int(r, "ModelIndex", m->model_index);
		put_int(r, "TriggerFlag_StartingLock", m->trigger_flag_starting_lock);
		put_int(r, "SoundIndex", m->sound_index);
		ao = json_object_new();
		put_int(ao, "Position", act->position);
		put_int(ao, "Axis", act->axis);
		put_int(ao, "Duration", act->duration);
		put_int(ao, "Magnitude", act->magnitude);
		put_int(ao, "NextObjectOffset", act->next_object_offset);
		put_int(ao, "PreviousObjectOffset", act->previous_object_offset);
		put_int(ao, "NextObjectIndex", act->next_object_index);
		put_int(ao, "Flags", act->flags);
		json_object_set_member(r, "ActionResource", obj_node(ao));
		json_object_set_member(res, "ModelResource", obj_node(r));
	} else if (obj->type == LF_RDB_RESOURCE_TYPE_LIGHT) {
		const LfRdbLightResource *l;

		l = &obj->resources.light_resource;
		r = json_object_new();
		put_int(r, "Unknown1", l->unknown1);
		put_int(r, "Unknown2", l->unknown2);
		put_int(r, "Radius", l->radius);
		json_object_set_member(res, "LightResource", obj_node(r));
	} else if (obj->type == LF_RDB_RESOURCE_TYPE_FLAT) {
		const LfRdbFlatResource *f;

		f = &obj->resources.flat_resource;
		r = json_object_new();
		put_int(r, "Position", f->position);
		put_int(r, "TextureArchive", f->texture_archive);
		put_int(r, "TextureRecord", f->texture_record);
		put_int(r, "Flags", f->flags);
		put_int(r, "Magnitude", f->magnitude);
		put_int(r, "SoundIndex", f->sound_index);
		put_int(r, "FactionOrMobileId", f->faction_or_mobile_id);
		put_int(r, "NextObjectOffset", f->next_object_offset);
		put_int(r, "Action", f->action);
		json_object_set_member(res, "FlatResource", obj_node(r));
	}
	json_object_set_member(o, "Resources", obj_node(res));
	return obj_node(o);
}

JsonNode *
lf_wd_rdb_to_json(
	LfRdbBlock *block,
	gint        index
){
	JsonObject *top;
	JsonObject *rdb;
	JsonObject *rmb;
	JsonObject *fld;
	JsonObject *rdi;
	JsonArray *a;
	guint i;
	guint j;

	g_return_val_if_fail(block != NULL, NULL);

	top = json_object_new();
	put_int(top, "Position", 0);
	put_int(top, "Index", index);
	put_str(top, "Name", block->name);
	put_str(top, "Type", "Rdb");

	/* an RDB block's RMB member is the default RmbBlockDesc */
	rmb = json_object_new();
	fld = json_object_new();
	put_int(fld, "NumBlockDataRecords", 0);
	put_int(fld, "NumMisc3dObjectRecords", 0);
	put_int(fld, "NumMiscFlatObjectRecords", 0);
	json_object_set_null_member(fld, "BlockPositions");
	json_object_set_null_member(fld, "BuildingDataList");
	json_object_set_null_member(fld, "BlockDataSizes");
	json_object_set_member(fld, "GroundData", obj_node(json_object_new()));
	json_object_set_null_member(fld, "AutoMapData");
	json_object_set_null_member(fld, "Name");
	json_object_set_null_member(fld, "OtherNames");
	json_object_set_member(rmb, "FldHeader", obj_node(fld));
	json_object_set_null_member(rmb, "SubRecords");
	json_object_set_null_member(rmb, "Misc3dObjectRecords");
	json_object_set_null_member(rmb, "MiscFlatObjectRecords");
	json_object_set_member(top, "RmbBlock", obj_node(rmb));

	rdb = json_object_new();
	a = json_array_new();
	for (i = 0; i < LF_RDB_MODEL_REFERENCE_COUNT; i++) {
		const LfRdbModelReference *ref;
		JsonObject *r;

		ref = &block->model_references[i];
		if (reference_unused(ref))
			break;
		r = json_object_new();
		put_str(r, "ModelId", ref->model_id);
		put_int(r, "ModelIdNum", ref->model_id_num);
		put_str(r, "Description", ref->description);
		json_array_add_element(a, obj_node(r));
	}
	json_object_set_member(rdb, "ModelReferenceList", arr_node(a));

	a = json_array_new();
	for (i = 0; i < block->n_roots; i++) {
		JsonObject *root;

		root = json_object_new();
		if (block->roots[i].objects == NULL) {
			json_object_set_null_member(root, "RdbObjects");
		} else {
			JsonArray *objects;

			objects = json_array_new();
			for (j = 0; j < block->roots[i].objects->len; j++)
				json_array_add_element(objects,
					rdb_object_to_json(&g_array_index(block->roots[i].objects, LfRdbObject, j)));
			json_object_set_member(root, "RdbObjects", arr_node(objects));
		}
		json_array_add_element(a, obj_node(root));
	}
	json_object_set_member(rdb, "ObjectRootList", arr_node(a));
	/* G7: the grid's shape, which Daggerfall Unity does not write: extra members it ignores,
	 * read back when they fit the roots (else the roots are one row) */
	if (block->header.width > 0 && block->header.height > 0 &&
	    (guint)block->header.width * (guint)block->header.height == block->n_roots) {
		put_int(rdb, "GridWidth", block->header.width);
		put_int(rdb, "GridHeight", block->header.height);
	}
	json_object_set_member(top, "RdbBlock", obj_node(rdb));

	rdi = json_object_new();
	json_object_set_null_member(rdi, "Data");
	json_object_set_member(top, "RdiBlock", obj_node(rdi));
	return obj_node(top);
}

/* copies @text into a fixed char[@size] field, NUL-terminated */
static void
copy_fixed_text(
	gchar       *dst,
	gsize        size,
	const gchar *text
){
	memset(dst, 0, size);
	if (text != NULL)
		g_strlcpy(dst, text, size);
}

static void
rdb_object_from_json(
	Rd          *rd,
	JsonObject  *o,
	const gchar *path,
	LfRdbObject *obj
){
	g_autofree gchar *rp = NULL;
	JsonObject *res;
	JsonObject *r;

	memset(obj, 0, sizeof(*obj));
	obj->position = (gint32)int_member(rd, o, path, "Position", G_MININT32, G_MAXINT32);
	obj->index = (gint)int_member(rd, o, path, "Index", G_MININT32, G_MAXINT32);
	obj->x_pos = (gint32)int_member(rd, o, path, "XPos", G_MININT32, G_MAXINT32);
	obj->y_pos = (gint32)int_member(rd, o, path, "YPos", G_MININT32, G_MAXINT32);
	obj->z_pos = (gint32)int_member(rd, o, path, "ZPos", G_MININT32, G_MAXINT32);
	obj->type = (LfRdbResourceType)enum_member(rd, o, path, "Type", rdb_resource_types,
	                                           1, 3, LF_RDB_RESOURCE_TYPE_MODEL);
	obj->resources.model_resource.action_resource.previous_object_offset = -1;
	obj->resources.model_resource.action_resource.next_object_index = -1;

	res = obj_member(rd, o, path, "Resources", FALSE);
	rp = sub_path(path, "Resources");
	if (obj->type == LF_RDB_RESOURCE_TYPE_MODEL) {
		g_autofree gchar *mp = NULL;
		g_autofree gchar *ap = NULL;
		LfRdbModelResource *m;
		LfRdbActionResource *act;
		JsonObject *ao;

		m = &obj->resources.model_resource;
		act = &m->action_resource;
		mp = sub_path(rp, "ModelResource");
		r = obj_member(rd, res, rp, "ModelResource", FALSE);
		m->x_rotation = (gint32)int_member(rd, r, mp, "XRotation", G_MININT32, G_MAXINT32);
		m->y_rotation = (gint32)int_member(rd, r, mp, "YRotation", G_MININT32, G_MAXINT32);
		m->z_rotation = (gint32)int_member(rd, r, mp, "ZRotation", G_MININT32, G_MAXINT32);
		m->model_index = (guint16)int_member(rd, r, mp, "ModelIndex", 0, LF_RDB_MODEL_REFERENCE_COUNT - 1);
		m->trigger_flag_starting_lock = (guint32)int_member(rd, r, mp, "TriggerFlag_StartingLock",
		                                                    0, G_MAXUINT32);
		m->sound_index = (guint8)int_member(rd, r, mp, "SoundIndex", 0, G_MAXUINT8);

		ap = sub_path(mp, "ActionResource");
		ao = obj_member(rd, r, mp, "ActionResource", FALSE);
		act->position = int_member(rd, ao, ap, "Position", G_MININT32, G_MAXINT32);
		act->axis = (guint8)int_member(rd, ao, ap, "Axis", 0, G_MAXUINT8);
		act->duration = (guint16)int_member(rd, ao, ap, "Duration", 0, G_MAXUINT16);
		act->magnitude = (guint16)int_member(rd, ao, ap, "Magnitude", 0, G_MAXUINT16);
		act->flags = (gint)int_member(rd, ao, ap, "Flags", 0, G_MAXUINT8);
		/* no action record: the classic reader leaves the link unset */
		act->next_object_offset = ao != NULL && json_object_has_member(ao, "NextObjectOffset")
		                          ? (gint32)int_member(rd, ao, ap, "NextObjectOffset", G_MININT32, G_MAXINT32)
		                          : 0;
		m->action_offset = act->position > 0 ? (gint32)act->position : 0;
		/* the links are rebuilt from the positions (link_root); what the
		 * file says stands where no action names this object (DFU trusts
		 * the file, and the block fixes add objects with zero links) */
		if (ao != NULL && json_object_has_member(ao, "PreviousObjectOffset"))
			act->previous_object_offset = (gint32)int_member(rd, ao, ap, "PreviousObjectOffset",
			                                                 G_MININT32, G_MAXINT32);
		if (ao != NULL && json_object_has_member(ao, "NextObjectIndex"))
			act->next_object_index = (gint32)int_member(rd, ao, ap, "NextObjectIndex",
			                                            G_MININT32, G_MAXINT32);
	} else if (obj->type == LF_RDB_RESOURCE_TYPE_LIGHT) {
		g_autofree gchar *lp = NULL;
		LfRdbLightResource *l;

		l = &obj->resources.light_resource;
		lp = sub_path(rp, "LightResource");
		r = obj_member(rd, res, rp, "LightResource", FALSE);
		l->unknown1 = (guint32)int_member(rd, r, lp, "Unknown1", 0, G_MAXUINT32);
		l->unknown2 = (guint32)int_member(rd, r, lp, "Unknown2", 0, G_MAXUINT32);
		l->radius = (guint16)int_member(rd, r, lp, "Radius", 0, G_MAXUINT16);
	} else {
		g_autofree gchar *fp = NULL;
		LfRdbFlatResource *f;

		f = &obj->resources.flat_resource;
		fp = sub_path(rp, "FlatResource");
		r = obj_member(rd, res, rp, "FlatResource", FALSE);
		f->position = int_member(rd, r, fp, "Position", G_MININT32, G_MAXINT32);
		f->texture_archive = (gint)int_member(rd, r, fp, "TextureArchive", 0, LF_RMB_MAX_TEXTURE_ARCHIVE);
		f->texture_record = (gint)int_member(rd, r, fp, "TextureRecord", 0, LF_RMB_MAX_TEXTURE_RECORD);
		f->texture_bitfield = texture_word(f->texture_archive, f->texture_record);
		f->flags = (guint16)int_member(rd, r, fp, "Flags", 0, G_MAXUINT16);
		f->magnitude = (guint8)int_member(rd, r, fp, "Magnitude", 0, G_MAXUINT8);
		f->sound_index = (guint8)int_member(rd, r, fp, "SoundIndex", 0, G_MAXUINT8);
		/* the id is the two bytes above, as the classic reader packs it */
		f->faction_or_mobile_id = (guint16)(f->magnitude | (guint16)(f->sound_index << 8));
		f->next_object_offset = (gint32)int_member(rd, r, fp, "NextObjectOffset", G_MININT32, G_MAXINT32);
		f->action = (guint8)int_member(rd, r, fp, "Action", 0, G_MAXUINT8);
	}
}

/*
 * link_root:
 * Rebuilds the links the classic reader derives (read_object_chain and
 * read_model_resource in lf-block.c): next/previous offsets of the list
 * and, for an action naming another object of the root by its position,
 * the target's index here and this object's position as the target's
 * previous object (first match wins).
 */
static void
link_root(RdbRoot *root)
{
	guint i;
	guint j;

	if (root->objects == NULL || root->objects->len == 0) {
		root->root_offset = -1;
		return;
	}
	root->root_offset = g_array_index(root->objects, LfRdbObject, 0).position;
	for (i = 0; i < root->objects->len; i++) {
		LfRdbObject *obj;

		obj = &g_array_index(root->objects, LfRdbObject, i);
		obj->next = i + 1 < root->objects->len
		            ? g_array_index(root->objects, LfRdbObject, i + 1).position : -1;
		obj->previous = i > 0 ? g_array_index(root->objects, LfRdbObject, i - 1).position : -1;
	}
	for (i = 0; i < root->objects->len; i++) {
		LfRdbObject *obj;
		LfRdbActionResource *act;

		obj = &g_array_index(root->objects, LfRdbObject, i);
		if (obj->type != LF_RDB_RESOURCE_TYPE_MODEL)
			continue;
		act = &obj->resources.model_resource.action_resource;
		if (obj->resources.model_resource.action_offset <= 0 || act->next_object_offset < 0)
			continue;
		for (j = 0; j < root->objects->len; j++) {
			LfRdbObject *target;

			target = &g_array_index(root->objects, LfRdbObject, j);
			if (target->position == act->next_object_offset) {
				act->next_object_index = (gint32)j;
				target->resources.model_resource.action_resource.previous_object_offset = obj->position;
				break;
			}
		}
	}
}

LfRdbBlock *
lf_wd_rdb_from_json(
	JsonNode     *node,
	const gchar  *name,
	const gchar  *what,
	GError      **error
){
	g_autoptr(LfRdbBlock) block = NULL;
	JsonObject *top;
	JsonObject *rdb;
	JsonArray *a;
	guint i;
	guint j;
	Rd rd;

	g_return_val_if_fail(node != NULL, NULL);

	rd.what = what;
	rd.error = error;
	rd.failed = FALSE;
	if (!JSON_NODE_HOLDS_OBJECT(node)) {
		rd_fail(&rd, "(root)", "expected an object");
		return NULL;
	}
	top = json_node_get_object(node);
	rdb = obj_member(&rd, top, NULL, "RdbBlock", TRUE);
	if (rd.failed)
		return NULL;

	block = lf_rdb_block_new_empty(name);
	a = bounded_array(&rd, rdb, "RdbBlock", "ModelReferenceList", LF_RDB_MODEL_REFERENCE_COUNT);
	for (i = 0; a != NULL && i < json_array_get_length(a) && !rd.failed; i++) {
		g_autofree gchar *ip = NULL;
		g_autofree gchar *id = NULL;
		g_autofree gchar *desc = NULL;
		LfRdbModelReference *ref;
		JsonObject *o;

		ip = item_path("RdbBlock.ModelReferenceList", i);
		o = arr_object(&rd, a, i, ip);
		ref = &block->model_references[i];
		id = str_member(&rd, o, ip, "ModelId");
		desc = str_member(&rd, o, ip, "Description");
		copy_fixed_text(ref->model_id, sizeof(ref->model_id), id);
		copy_fixed_text(ref->description, sizeof(ref->description), desc);
		ref->model_id_num = (guint32)int_member(&rd, o, ip, "ModelIdNum", 0, G_MAXUINT32);
	}

	/* the entries past the list read as unused, as the classic ones do
	 * (non-ASCII descriptions), so a dump of this block cuts there too */
	for (i = a != NULL ? json_array_get_length(a) : 0; i < LF_RDB_MODEL_REFERENCE_COUNT; i++)
		memset(block->model_references[i].description, 0xff, 3);

	/* one root per grid cell; DFU does not write the header, so the
	 * grid is one row of the roots */
	a = arr_member(&rd, rdb, "RdbBlock", "ObjectRootList");
	if (rd.failed)
		return NULL;
	block->n_roots = a != NULL ? json_array_get_length(a) : 0;
	block->roots = g_new0(RdbRoot, MAX(block->n_roots, 1));
	block->header.width = block->n_roots;
	block->header.height = block->n_roots > 0 ? 1 : 0;
	/* G7: the shape this writer keeps (GridWidth x GridHeight), when it fits the roots */
	if (json_object_has_member(rdb, "GridWidth") && json_object_has_member(rdb, "GridHeight")) {
		gint64 gw;
		gint64 gh;

		gw = int_member(&rd, rdb, "RdbBlock", "GridWidth", 0, 4096);
		gh = int_member(&rd, rdb, "RdbBlock", "GridHeight", 0, 4096);
		if (!rd.failed && gw > 0 && gh > 0 && (guint64)gw * (guint64)gh == block->n_roots) {
			block->header.width = (gint)gw;
			block->header.height = (gint)gh;
		}
	}
	for (i = 0; i < block->n_roots && !rd.failed; i++) {
		g_autofree gchar *ip = NULL;
		JsonObject *root;
		JsonArray *objects;

		ip = item_path("RdbBlock.ObjectRootList", i);
		root = arr_object(&rd, a, i, ip);
		block->roots[i].root_offset = -1;
		objects = arr_member(&rd, root, ip, "RdbObjects");
		if (objects == NULL)
			continue;
		block->roots[i].objects = g_array_new(FALSE, TRUE, sizeof(LfRdbObject));
		for (j = 0; j < json_array_get_length(objects) && !rd.failed; j++) {
			g_autofree gchar *op = NULL;
			LfRdbObject obj;

			op = g_strdup_printf("%s.RdbObjects[%u]", ip, j);
			rdb_object_from_json(&rd, arr_object(&rd, objects, j, op), op, &obj);
			g_array_append_val(block->roots[i].objects, obj);
		}
		link_root(&block->roots[i]);
	}
	if (rd.failed)
		return NULL;
	return (LfRdbBlock *)g_steal_pointer(&block);
}

/* ================================================================== */
/* Locations                                                           */
/* ================================================================== */

/* LocationRecordElementHeader; NULL writes the default struct */
static JsonNode *
record_header_to_json(const LfLocationRecordHeader *h)
{
	JsonObject *o;

	o = json_object_new();
	put_int(o, "X", h != NULL ? h->x : 0);
	put_int(o, "Y", h != NULL ? h->y : 0);
	put_int(o, "IsExterior", h != NULL ? h->is_exterior : 0);
	put_int(o, "Unknown2", h != NULL ? h->unknown2 : 0);
	put_int(o, "LocationId", h != NULL ? h->location_id : 0);
	put_int(o, "IsInterior", h != NULL ? h->is_interior : 0);
	put_int(o, "ExteriorLocationId", h != NULL ? h->exterior_location_id : 0);
	put_str(o, "LocationName", h != NULL ? h->location_name : NULL);
	return obj_node(o);
}

/* reads a record header; the name is returned (owned) */
static gchar *
record_header_from_json(
	Rd                     *rd,
	JsonObject             *element,
	const gchar            *path,
	LfLocationRecordHeader *h
){
	g_autofree gchar *hp = NULL;
	JsonObject *o;

	memset(h, 0, sizeof(*h));
	hp = sub_path(path, "Header");
	o = obj_member(rd, element, path, "Header", FALSE);
	if (o == NULL)
		return NULL;
	h->x = (gint32)int_member(rd, o, hp, "X", G_MININT32, G_MAXINT32);
	h->y = (gint32)int_member(rd, o, hp, "Y", G_MININT32, G_MAXINT32);
	h->is_exterior = (guint16)int_member(rd, o, hp, "IsExterior", 0, G_MAXUINT16);
	h->unknown2 = (guint32)int_member(rd, o, hp, "Unknown2", 0, G_MAXUINT32);
	h->location_id = (guint16)int_member(rd, o, hp, "LocationId", 0, G_MAXUINT16);
	h->is_interior = (guint16)int_member(rd, o, hp, "IsInterior", 0, G_MAXUINT16);
	h->exterior_location_id = (guint32)int_member(rd, o, hp, "ExteriorLocationId", 0, G_MAXUINT32);
	return str_member(rd, o, hp, "LocationName");
}

JsonNode *
lf_wd_location_to_json(LfLocation *loc)
{
	LfClimateSettings climate;
	JsonObject *top;
	JsonObject *mt;
	JsonObject *ext;
	JsonObject *el;
	JsonObject *ed;
	JsonObject *dun;
	JsonObject *dh;
	JsonObject *cl;
	JsonArray *a;
	guint total;
	guint i;

	g_return_val_if_fail(loc != NULL, NULL);

	top = json_object_new();
	json_object_set_boolean_member(top, "Loaded", TRUE);
	put_str(top, "Name", loc->name);
	put_str(top, "RegionName", lf_maps_file_get_region_name(loc->region_index));
	json_object_set_boolean_member(top, "HasDungeon", loc->has_dungeon);

	mt = json_object_new();
	put_int(mt, "MapId", loc->summary.map_id);
	put_int(mt, "Latitude", loc->summary.latitude);
	put_int(mt, "Longitude", loc->summary.longitude);
	put_enum(mt, "LocationType", location_types, loc->summary.location_type);
	put_enum(mt, "DungeonType", dungeon_types, loc->summary.dungeon_type);
	json_object_set_boolean_member(mt, "Discovered", loc->summary.discovered);
	put_int(mt, "Key", loc->summary.key);
	json_object_set_member(top, "MapTableData", obj_node(mt));

	/* Exterior */
	ext = json_object_new();
	el = json_object_new();
	json_object_set_member(el, "Header", record_header_to_json(&loc->exterior_header));
	json_object_set_member(ext, "RecordElement", obj_node(el));
	put_int(ext, "BuildingCount", loc->n_buildings);
	a = json_array_new();
	for (i = 0; i < loc->n_buildings; i++) {
		const LfLocationBuilding *b;

		b = &loc->buildings[i];
		json_array_add_element(a, building_data_to_json(b->name_seed, b->faction_id, b->sector,
		                                                 b->location_id, b->building_type, b->quality));
	}
	json_object_set_member(ext, "Buildings", arr_node(a));
	ed = json_object_new();
	put_str(ed, "AnotherName", loc->another_name);
	put_int(ed, "MapId", loc->exterior_map_id);
	put_int(ed, "LocationId", loc->exterior_location_id);
	put_int(ed, "Width", loc->width);
	put_int(ed, "Height", loc->height);
	put_int(ed, "PortTownAndUnknown", loc->port_town);
	a = json_array_new();
	total = (guint)loc->width * loc->height;
	for (i = 0; i < total; i++)
		json_array_add_string_element(a, loc->block_names[i]);
	json_object_set_member(ed, "BlockNames", arr_node(a));
	json_object_set_member(ext, "ExteriorData", obj_node(ed));
	json_object_set_member(top, "Exterior", obj_node(ext));

	/* Dungeon (the default struct when there is none) */
	dun = json_object_new();
	el = json_object_new();
	json_object_set_member(el, "Header", record_header_to_json(loc->has_dungeon ? &loc->dungeon_header : NULL));
	json_object_set_member(dun, "RecordElement", obj_node(el));
	dh = json_object_new();
	put_int(dh, "BlockCount", loc->has_dungeon ? loc->n_dungeon_blocks : 0);
	json_object_set_member(dun, "Header", obj_node(dh));
	if (loc->has_dungeon) {
		a = json_array_new();
		for (i = 0; i < loc->n_dungeon_blocks; i++) {
			const LfDungeonBlock *b;
			JsonObject *bo;

			b = &loc->dungeon_blocks[i];
			bo = json_object_new();
			put_int(bo, "X", b->x);
			put_int(bo, "Z", b->z);
			json_object_set_boolean_member(bo, "IsStartingBlock", b->is_starting_block);
			put_str(bo, "BlockName", b->block_name);
			put_int(bo, "WaterLevel", 0);
			json_object_set_boolean_member(bo, "CastleBlock", FALSE);
			json_array_add_element(a, obj_node(bo));
		}
		json_object_set_member(dun, "Blocks", arr_node(a));
	} else {
		json_object_set_null_member(dun, "Blocks");
	}
	json_object_set_member(top, "Dungeon", obj_node(dun));

	/* Climate (GetWorldClimateSettings; Names is never set by DFU) */
	lf_maps_file_get_world_climate_settings(loc->climate >= 0 ? loc->climate : LF_CLIMATE_DEFAULT,
	                                        &climate);
	cl = json_object_new();
	put_int(cl, "WorldClimate", loc->climate >= 0 ? loc->climate : LF_CLIMATE_DEFAULT);
	put_enum(cl, "ClimateType", climate_base_types, climate.climate_type);
	put_enum(cl, "NatureSet", nature_sets, climate.nature_archive);
	put_int(cl, "GroundArchive", climate.ground_archive);
	put_int(cl, "NatureArchive", climate.nature_archive);
	put_int(cl, "SkyBase", climate.sky_base);
	put_enum(cl, "People", faction_races, climate.people);
	put_enum(cl, "Names", faction_races, 0);
	json_object_set_member(top, "Climate", obj_node(cl));

	put_int(top, "Politic", loc->politic >= 0 ? loc->politic : 0);
	put_int(top, "RegionIndex", loc->region_index);
	put_int(top, "LocationIndex", loc->location_index);
	return obj_node(top);
}

LfLocation *
lf_wd_location_from_json(
	JsonNode     *node,
	guint         region,
	const gchar  *what,
	GError      **error
){
	g_autoptr(LfLocation) loc = NULL;
	JsonObject *top;
	JsonObject *mt;
	JsonObject *ext;
	JsonObject *ed;
	JsonObject *cl;
	JsonArray *a;
	guint total;
	guint i;
	Rd rd;

	g_return_val_if_fail(node != NULL, NULL);

	rd.what = what;
	rd.error = error;
	rd.failed = FALSE;
	if (!JSON_NODE_HOLDS_OBJECT(node)) {
		rd_fail(&rd, "(root)", "expected an object");
		return NULL;
	}
	top = json_node_get_object(node);

	loc = lf_location_new_private();
	loc->region_index = region;
	loc->name = str_member(&rd, top, NULL, "Name");
	if (!rd.failed && (loc->name == NULL || loc->name[0] == '\0'))
		rd_fail(&rd, "Name", "a location needs a name");
	loc->location_index = (guint)int_member(&rd, top, NULL, "LocationIndex", 0, G_MAXINT32);

	/* MapTableData: the region's summary of the location */
	mt = obj_member(&rd, top, NULL, "MapTableData", TRUE);
	loc->summary.map_id = (gint32)int_member(&rd, mt, "MapTableData", "MapId", G_MININT32, G_MAXINT32);
	loc->summary.latitude = (gint32)int_member(&rd, mt, "MapTableData", "Latitude", 0, 0xffff);
	loc->summary.longitude = (gint32)int_member(&rd, mt, "MapTableData", "Longitude", 0, 0x1ffff);
	loc->summary.location_type = (LfLocationType)enum_member(&rd, mt, "MapTableData", "LocationType",
	                                                         location_types, 0, 0xffff, 0);
	loc->summary.dungeon_type = (LfDungeonType)enum_member(&rd, mt, "MapTableData", "DungeonType",
	                                                       dungeon_types, 0, 255,
	                                                       LF_DUNGEON_TYPE_NO_DUNGEON);
	loc->summary.discovered = bool_member(&rd, mt, "MapTableData", "Discovered");
	loc->summary.key = (guint32)int_member(&rd, mt, "MapTableData", "Key", 0, G_MAXUINT32);
	lf_map_coords_longitude_latitude_to_map_pixel(loc->summary.longitude, loc->summary.latitude,
	                                              &loc->summary.map_pixel_x, &loc->summary.map_pixel_y);

	/* Exterior */
	ext = obj_member(&rd, top, NULL, "Exterior", TRUE);
	loc->exterior_name = record_header_from_json(&rd, obj_member(&rd, ext, "Exterior", "RecordElement", FALSE),
	                                             "Exterior.RecordElement", &loc->exterior_header);
	a = arr_member(&rd, ext, "Exterior", "Buildings");
	loc->n_buildings = a != NULL ? json_array_get_length(a) : 0;
	if (loc->n_buildings > G_MAXUINT16)
		rd_fail(&rd, "Exterior.Buildings", "%u buildings exceed the 16-bit count", loc->n_buildings);
	loc->buildings = g_new0(LfLocationBuilding, MAX(loc->n_buildings, 1));
	for (i = 0; i < loc->n_buildings && !rd.failed; i++) {
		g_autofree gchar *ip = NULL;
		LfRmbBuildingData bd;
		LfLocationBuilding *b;

		ip = item_path("Exterior.Buildings", i);
		building_data_from_json(&rd, arr_object(&rd, a, i, ip), ip, &bd);
		b = &loc->buildings[i];
		b->name_seed = bd.name_seed;
		b->faction_id = bd.faction_id;
		b->sector = bd.sector;
		b->location_id = bd.location_id;
		b->building_type = bd.building_type;
		b->quality = bd.quality;
	}

	ed = obj_member(&rd, ext, "Exterior", "ExteriorData", TRUE);
	loc->another_name = str_member(&rd, ed, "Exterior.ExteriorData", "AnotherName");
	loc->exterior_map_id = (gint32)int_member(&rd, ed, "Exterior.ExteriorData", "MapId", G_MININT32, G_MAXINT32);
	loc->exterior_location_id = (guint32)int_member(&rd, ed, "Exterior.ExteriorData", "LocationId",
	                                                0, G_MAXUINT32);
	loc->width = (guint8)int_member(&rd, ed, "Exterior.ExteriorData", "Width", 0, 8);
	loc->height = (guint8)int_member(&rd, ed, "Exterior.ExteriorData", "Height", 0, 8);
	loc->port_town = (guint8)int_member(&rd, ed, "Exterior.ExteriorData", "PortTownAndUnknown", 0, G_MAXUINT8);
	total = (guint)loc->width * loc->height;
	a = sized_array(&rd, ed, "Exterior.ExteriorData", "BlockNames", total);
	if (!rd.failed && a == NULL && total > 0)
		rd_fail(&rd, "Exterior.ExteriorData.BlockNames", "missing for a %u x %u exterior",
		        (guint)loc->width, (guint)loc->height);
	loc->block_names = g_new0(gchar *, (gsize)total + 1);
	for (i = 0; i < total && !rd.failed; i++) {
		JsonNode *n;

		n = json_array_get_element(a, i);
		if (n != NULL && JSON_NODE_HOLDS_VALUE(n) && json_node_get_value_type(n) == G_TYPE_STRING &&
		    json_node_get_string(n)[0] != '\0') {
			loc->block_names[i] = g_strdup(json_node_get_string(n));
		} else {
			g_autofree gchar *ip = NULL;

			ip = item_path("Exterior.ExteriorData.BlockNames", i);
			rd_fail(&rd, ip, "expected a block name");
		}
	}

	/* Dungeon, only when the location says it has one */
	loc->has_dungeon = bool_member(&rd, top, NULL, "HasDungeon");
	if (loc->has_dungeon && !rd.failed) {
		JsonObject *dun;

		dun = obj_member(&rd, top, NULL, "Dungeon", TRUE);
		loc->dungeon_name = record_header_from_json(&rd, obj_member(&rd, dun, "Dungeon", "RecordElement", FALSE),
		                                            "Dungeon.RecordElement", &loc->dungeon_header);
		a = bounded_array(&rd, dun, "Dungeon", "Blocks", G_MAXUINT16);
		loc->n_dungeon_blocks = a != NULL ? json_array_get_length(a) : 0;
		if (!rd.failed && loc->n_dungeon_blocks == 0)
			rd_fail(&rd, "Dungeon.Blocks", "a location with a dungeon needs its blocks");
		loc->dungeon_blocks = g_new0(LfDungeonBlock, MAX(loc->n_dungeon_blocks, 1));
		loc->dungeon_block_names = g_new0(gchar *, (gsize)loc->n_dungeon_blocks + 1);
		for (i = 0; i < loc->n_dungeon_blocks && !rd.failed; i++) {
			g_autofree gchar *ip = NULL;
			LfDungeonBlock *b;
			JsonObject *bo;

			ip = item_path("Dungeon.Blocks", i);
			bo = arr_object(&rd, a, i, ip);
			b = &loc->dungeon_blocks[i];
			b->x = (gint8)int_member(&rd, bo, ip, "X", G_MININT8, G_MAXINT8);
			b->z = (gint8)int_member(&rd, bo, ip, "Z", G_MININT8, G_MAXINT8);
			b->is_starting_block = bool_member(&rd, bo, ip, "IsStartingBlock");
			loc->dungeon_block_names[i] = str_member(&rd, bo, ip, "BlockName");
			if (!rd.failed && (loc->dungeon_block_names[i] == NULL ||
			                   lf_block_type_from_name(loc->dungeon_block_names[i]) != LF_BLOCK_TYPE_RDB))
				rd_fail(&rd, ip, "BlockName must name an .RDB block");
		}
	} else {
		loc->n_dungeon_blocks = 0;
		loc->dungeon_blocks = g_new0(LfDungeonBlock, 1);
		loc->dungeon_block_names = g_new0(gchar *, 1);
	}

	/* climate and politics as the location carries them */
	cl = obj_member(&rd, top, NULL, "Climate", FALSE);
	loc->climate = cl != NULL && json_object_has_member(cl, "WorldClimate")
	               ? (gint)int_member(&rd, cl, "Climate", "WorldClimate", 0, 255) : -1;
	loc->politic = json_object_has_member(top, "Politic")
	               ? (gint)int_member(&rd, top, NULL, "Politic", 0, 255) : -1;

	if (rd.failed)
		return NULL;
	lf_location_fix_pointers(loc);
	return (LfLocation *)g_steal_pointer(&loc);
}

/* ================================================================== */
/* Buildings                                                           */
/* ================================================================== */

JsonNode *
lf_wd_building_to_json(
	LfRmbBlock *block,
	guint       record
){
	const LfRmbBuildingData *bd;
	JsonObject *o;

	g_return_val_if_fail(block != NULL, NULL);
	if (record >= block->subrecords->len)
		return NULL;

	bd = &block->building_data[record];
	o = json_object_new();
	put_int(o, "FactionId", bd->faction_id);
	/* BuildingReplacementData.BuildingType is a plain int */
	put_int(o, "BuildingType", bd->building_type);
	put_int(o, "Quality", bd->quality);
	put_int(o, "NameSeed", bd->name_seed);
	json_object_set_member(o, "RmbSubRecord", subrecord_to_json(block, record));
	json_object_set_null_member(o, "AutoMapData");
	return obj_node(o);
}

LfWorldDataBuilding *
lf_wd_building_from_json(
	JsonNode     *node,
	const gchar  *what,
	GError      **error
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autofree guint8 *automap = NULL;
	JsonObject *top;
	JsonObject *sub;
	JsonArray *a;
	gint building_type;
	guint i;
	Rd rd;

	g_return_val_if_fail(node != NULL, NULL);

	rd.what = what;
	rd.error = error;
	rd.failed = FALSE;
	if (!JSON_NODE_HOLDS_OBJECT(node)) {
		rd_fail(&rd, "(root)", "expected an object");
		return NULL;
	}
	top = json_node_get_object(node);

	/* the one subrecord rides in a one-building block */
	block = lf_rmb_block_new_empty("building");
	lf_rmb_block_set_subrecord_count(block, 1);
	block->num_block_data_records = 1;
	sub = obj_member(&rd, top, NULL, "RmbSubRecord", TRUE);
	if (rd.failed)
		return NULL;
	subrecord_from_json(&rd, sub, "RmbSubRecord", block, 0);

	block->building_data[0].faction_id = (guint16)int_member(&rd, top, NULL, "FactionId", 0, G_MAXUINT16);
	building_type = (gint)enum_member(&rd, top, NULL, "BuildingType", building_types, 0, G_MAXUINT8, 0);
	block->building_data[0].building_type = (guint8)building_type;
	block->building_data[0].quality = (guint8)int_member(&rd, top, NULL, "Quality", 0, G_MAXUINT8);
	block->building_data[0].name_seed = (guint16)int_member(&rd, top, NULL, "NameSeed", 0, G_MAXUINT16);

	/* AutoMapData: optional, 64 x 64 when given */
	a = sized_array(&rd, top, NULL, "AutoMapData", RMB_AUTOMAP_BYTES);
	if (a != NULL && !rd.failed) {
		automap = (guint8 *)g_malloc(RMB_AUTOMAP_BYTES);
		for (i = 0; i < RMB_AUTOMAP_BYTES && !rd.failed; i++) {
			g_autofree gchar *ip = NULL;

			ip = item_path("AutoMapData", i);
			automap[i] = (guint8)node_int(&rd, json_array_get_element(a, i), ip, 0, G_MAXUINT8, 0);
		}
	}
	if (rd.failed)
		return NULL;
	return lf_world_data_building_new_private(block, automap);
}

/* ================================================================== */
/* Station records (gaps, G10)                                          */
/* ================================================================== */

GPtrArray *
lf_wd_stations_from_json(
	JsonNode     *node,
	const gchar  *what,
	GError      **error
){
	g_autoptr(GPtrArray) out = NULL;
	JsonObject *top;
	JsonArray *list;
	guint i;
	Rd rd;

	g_return_val_if_fail(node != NULL, NULL);

	rd.what = what;
	rd.error = error;
	rd.failed = FALSE;
	if (!JSON_NODE_HOLDS_OBJECT(node)) {
		rd_fail(&rd, "(root)", "expected an object");
		return NULL;
	}
	top = json_node_get_object(node);
	list = arr_member(&rd, top, NULL, "Stations");
	if (list == NULL && !rd.failed)
		rd_fail(&rd, "Stations", "missing");
	if (rd.failed)
		return NULL;
	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_world_data_station_free);
	for (i = 0; i < json_array_get_length(list) && !rd.failed; i++) {
		g_autofree gchar *ip = item_path("Stations", i);
		g_autoptr(LfWorldDataStation) st = g_new0(LfWorldDataStation, 1);
		JsonObject *o;
		JsonArray *pos;
		guint k;

		o = arr_object(&rd, list, i, ip);
		if (o == NULL)
			break;
		st->station = str_member(&rd, o, ip, "Station");
		if (!rd.failed && (st->station == NULL || st->station[0] == '\0')) {
			g_autofree gchar *pp = sub_path(ip, "Station");

			rd_fail(&rd, pp, "missing");
		}
		st->block = str_member(&rd, o, ip, "Block");
		if (st->block != NULL) {
			gchar *up = g_ascii_strup(st->block, -1);

			g_free(st->block);
			st->block = up;
		}
		st->record = member(o, "Record") != NULL ? (gint)int_member(&rd, o, ip, "Record", -1, LF_RMB_MAX_SUBRECORDS - 1)
		                                         : -1;
		st->location = str_member(&rd, o, ip, "Location");
		pos = sized_array(&rd, o, ip, "Position", 3);
		if (pos == NULL && !rd.failed) {
			g_autofree gchar *pp = sub_path(ip, "Position");

			rd_fail(&rd, pp, "missing");
		}
		for (k = 0; k < 3 && !rd.failed; k++) {
			JsonNode *v = json_array_get_element(pos, k);
			g_autofree gchar *pp = sub_path(ip, "Position");

			if (!JSON_NODE_HOLDS_VALUE(v) || (json_node_get_value_type(v) != G_TYPE_INT64 &&
			                                  json_node_get_value_type(v) != G_TYPE_DOUBLE) ||
			    !isfinite(json_node_get_double(v))) {
				rd_fail(&rd, pp, "expected three numbers");
				break;
			}
			st->position[k] = (gfloat)json_node_get_double(v);
		}
		if (!rd.failed)
			g_ptr_array_add(out, g_steal_pointer(&st));
	}
	if (rd.failed)
		return NULL;
	return g_steal_pointer(&out);
}
