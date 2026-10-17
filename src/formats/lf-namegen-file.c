/*
 * lf-namegen-file.c - Daggerfall NAMEGEN.DAT name generator data
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity never parses NAMEGEN.DAT at run time; it ships the
 * data converted to Assets/Resources/NameGen.txt and names the banks in
 * Assets/Scripts/Game/Utility/NameHelper.cs (BankTypes, setCount),
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.  The binary
 * layout below was derived from the file itself and checked against
 * that conversion (bank order, set counts, part counts).  M9 also reads
 * that JSON form (lf_namegen_file_new_from_dfu_json()), the file
 * translation packs ship as Text/NameGen.txt.
 *
 * File layout:
 *   per bank (11): u32 offset[6], u32 count[6]     (48 bytes each)
 *   parts: count[s] fixed 10-byte NUL-padded strings at offset[s]
 *   an unused set has offset 0 and count 0
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <json-glib/json-glib.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfNameBank, lf_name_bank,
	G_DEFINE_ENUM_VALUE(LF_NAME_BANK_BRETON, "breton"),
	G_DEFINE_ENUM_VALUE(LF_NAME_BANK_REDGUARD, "redguard"),
	G_DEFINE_ENUM_VALUE(LF_NAME_BANK_NORD, "nord"),
	G_DEFINE_ENUM_VALUE(LF_NAME_BANK_DARK_ELF, "dark-elf"),
	G_DEFINE_ENUM_VALUE(LF_NAME_BANK_HIGH_ELF, "high-elf"),
	G_DEFINE_ENUM_VALUE(LF_NAME_BANK_WOOD_ELF, "wood-elf"),
	G_DEFINE_ENUM_VALUE(LF_NAME_BANK_KHAJIIT, "khajiit"),
	G_DEFINE_ENUM_VALUE(LF_NAME_BANK_IMPERIAL, "imperial"),
	G_DEFINE_ENUM_VALUE(LF_NAME_BANK_MONSTER1, "monster1"),
	G_DEFINE_ENUM_VALUE(LF_NAME_BANK_MONSTER2, "monster2"),
	G_DEFINE_ENUM_VALUE(LF_NAME_BANK_MONSTER3, "monster3"),
	G_DEFINE_ENUM_VALUE(LF_NAME_BANK_COUNT, "count"))

struct _LfNamegenFile {
	GObject  parent_instance;

	/* NULL-terminated part vectors; never NULL after a successful load */
	GStrv    parts[LF_NAME_BANK_COUNT][LF_NAMEGEN_SETS_PER_BANK];
};

G_DEFINE_FINAL_TYPE(LfNamegenFile, lf_namegen_file, G_TYPE_OBJECT)

static void
lf_namegen_file_finalize(GObject *object)
{
	LfNamegenFile *self;
	guint b;
	guint s;

	self = LF_NAMEGEN_FILE(object);
	for (b = 0; b < LF_NAME_BANK_COUNT; b++)
		for (s = 0; s < LF_NAMEGEN_SETS_PER_BANK; s++)
			g_strfreev(self->parts[b][s]);

	G_OBJECT_CLASS(lf_namegen_file_parent_class)->finalize(object);
}

static void
lf_namegen_file_class_init(LfNamegenFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_namegen_file_finalize;
}

static void
lf_namegen_file_init(LfNamegenFile *self)
{
	(void)self;
}

/*
 * read_set:
 * Reads @count parts at @offset.  The parts must lie wholly inside the
 * file; bytes after a part's NUL are padding.
 */
static GStrv
read_set(
	const guint8  *data,
	gsize          length,
	guint32        offset,
	guint32        count,
	guint          bank,
	guint          set,
	GError       **error
){
	LfBinReader r;
	GStrv parts;
	guint32 i;

	if (count > 0 && ((gsize)offset > length ||
	                  (gsize)count > (length - offset) / LF_NAMEGEN_PART_SIZE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "NAMEGEN.DAT bank %u set %u: %u parts at offset %u lie outside the file",
		            bank, set, count, offset);
		return NULL;
	}

	parts = g_new0(gchar *, (gsize)count + 1);
	lf_bin_reader_init(&r, data, length);
	lf_bin_reader_seek(&r, offset);
	for (i = 0; i < count; i++) {
		g_autofree gchar *raw = NULL;

		raw = lf_bin_reader_fixed_string(&r, LF_NAMEGEN_PART_SIZE);
		parts[i] = g_utf8_make_valid(raw, -1);
	}
	return parts;
}

static gboolean
parse(
	LfNamegenFile  *self,
	GBytes         *bytes,
	GError        **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	guint b;

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	lf_bin_reader_init(&r, data, length);

	for (b = 0; b < LF_NAME_BANK_COUNT; b++) {
		guint32 offsets[LF_NAMEGEN_SETS_PER_BANK];
		guint32 counts[LF_NAMEGEN_SETS_PER_BANK];
		guint s;

		for (s = 0; s < LF_NAMEGEN_SETS_PER_BANK; s++)
			offsets[s] = lf_bin_reader_u32(&r);
		for (s = 0; s < LF_NAMEGEN_SETS_PER_BANK; s++)
			counts[s] = lf_bin_reader_u32(&r);
		if (!lf_bin_reader_check(&r, "NAMEGEN.DAT header", error))
			return FALSE;

		for (s = 0; s < LF_NAMEGEN_SETS_PER_BANK; s++) {
			self->parts[b][s] = read_set(data, length, offsets[s], counts[s], b, s, error);
			if (self->parts[b][s] == NULL)
				return FALSE;
		}
	}
	return TRUE;
}

LfNamegenFile *
lf_namegen_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfNamegenFile) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfNamegenFile *)g_object_new(LF_TYPE_NAMEGEN_FILE, NULL);
	if (!parse(self, bytes, error))
		return NULL;
	return (LfNamegenFile *)g_steal_pointer(&self);
}

LfNamegenFile *
lf_namegen_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autofree gchar *contents = NULL;
	g_autoptr(GBytes) bytes = NULL;
	gsize length;

	g_return_val_if_fail(path != NULL, NULL);

	if (!g_file_get_contents(path, &contents, &length, error))
		return NULL;
	bytes = g_bytes_new_take(g_steal_pointer(&contents), length);
	return lf_namegen_file_new_from_bytes(bytes, error);
}

guint
lf_namegen_file_get_set_count(
	LfNamegenFile *self,
	LfNameBank     bank
){
	guint s;

	g_return_val_if_fail(LF_IS_NAMEGEN_FILE(self), 0);
	if ((guint)bank >= LF_NAME_BANK_COUNT)
		return 0;
	for (s = LF_NAMEGEN_SETS_PER_BANK; s > 0; s--) {
		if (self->parts[bank][s - 1][0] != NULL)
			return s;
	}
	return 0;
}

guint
lf_namegen_file_get_part_count(
	LfNamegenFile *self,
	LfNameBank     bank,
	guint          set
){
	g_return_val_if_fail(LF_IS_NAMEGEN_FILE(self), 0);
	if ((guint)bank >= LF_NAME_BANK_COUNT || set >= LF_NAMEGEN_SETS_PER_BANK)
		return 0;
	return g_strv_length(self->parts[bank][set]);
}

const gchar * const *
lf_namegen_file_get_parts(
	LfNamegenFile *self,
	LfNameBank     bank,
	guint          set
){
	g_return_val_if_fail(LF_IS_NAMEGEN_FILE(self), NULL);
	if ((guint)bank >= LF_NAME_BANK_COUNT || set >= LF_NAMEGEN_SETS_PER_BANK)
		return NULL;
	return (const gchar * const *)self->parts[bank][set];
}

/* --- Daggerfall Unity's NameGen.txt (M9) --- */

/* DFU's NameHelper.BankTypes names, in LfNameBank order */
static const gchar * const dfu_bank_names[LF_NAME_BANK_COUNT] = {
	"Breton", "Redguard", "Nord", "DarkElf", "HighElf", "WoodElf",
	"Khajiit", "Imperial", "Monster1", "Monster2", "Monster3"
};

/* every set an empty vector */
static void
fill_empty(LfNamegenFile *self)
{
	guint b;
	guint s;

	for (b = 0; b < LF_NAME_BANK_COUNT; b++)
		for (s = 0; s < LF_NAMEGEN_SETS_PER_BANK; s++)
			if (self->parts[b][s] == NULL)
				self->parts[b][s] = g_new0(gchar *, 1);
}

/* one bank object: {"setCount": n, "sets": [{"setIndex": i, "parts": [...]}]} */
static gboolean
read_dfu_bank(
	LfNamegenFile  *self,
	guint           bank,
	JsonNode       *node,
	GError        **error
){
	JsonObject *object;
	JsonArray *sets;
	guint i;

	if (!JSON_NODE_HOLDS_OBJECT(node) ||
	    !json_object_has_member(json_node_get_object(node), "sets") ||
	    !JSON_NODE_HOLDS_ARRAY(json_object_get_member(json_node_get_object(node), "sets"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "NameGen.txt: bank %s has no sets array", dfu_bank_names[bank]);
		return FALSE;
	}
	object = json_node_get_object(node);
	sets = json_object_get_array_member(object, "sets");
	for (i = 0; i < json_array_get_length(sets); i++) {
		JsonNode *set_node;
		JsonObject *set;
		JsonArray *parts;
		g_autoptr(GPtrArray) out = NULL;
		gint64 index;
		guint p;

		set_node = json_array_get_element(sets, i);
		if (!JSON_NODE_HOLDS_OBJECT(set_node))
			goto bad_set;
		set = json_node_get_object(set_node);
		index = json_object_has_member(set, "setIndex")
			? json_object_get_int_member(set, "setIndex") : (gint64)i;
		if (index < 0 || index >= LF_NAMEGEN_SETS_PER_BANK ||
		    !json_object_has_member(set, "parts") ||
		    !JSON_NODE_HOLDS_ARRAY(json_object_get_member(set, "parts")))
			goto bad_set;
		parts = json_object_get_array_member(set, "parts");
		out = g_ptr_array_new_with_free_func(g_free);
		for (p = 0; p < json_array_get_length(parts); p++) {
			JsonNode *part;

			part = json_array_get_element(parts, p);
			if (!JSON_NODE_HOLDS_VALUE(part) ||
			    json_node_get_value_type(part) != G_TYPE_STRING)
				goto bad_set;
			g_ptr_array_add(out, g_strdup(json_node_get_string(part)));
		}
		g_ptr_array_add(out, NULL);
		g_strfreev(self->parts[bank][index]);
		self->parts[bank][index] = (GStrv)g_ptr_array_free(g_steal_pointer(&out), FALSE);
		continue;
bad_set:
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "NameGen.txt: bank %s, set %u is malformed", dfu_bank_names[bank], i);
		return FALSE;
	}
	return TRUE;
}

LfNamegenFile *
lf_namegen_file_new_from_dfu_json(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(JsonParser) parser = NULL;
	g_autoptr(LfNamegenFile) self = NULL;
	GError *local = NULL;
	JsonObject *root;
	const gchar *data;
	gsize length;
	guint b;

	g_return_val_if_fail(bytes != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	data = (const gchar *)g_bytes_get_data(bytes, &length);
	/* the byte order mark Windows editors write */
	if (length >= 3 && memcmp(data, "\xEF\xBB\xBF", 3) == 0) {
		data += 3;
		length -= 3;
	}
	parser = json_parser_new();
	if (!json_parser_load_from_data(parser, data, (gssize)length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "NameGen.txt: %s", local->message);
		g_error_free(local);
		return NULL;
	}
	if (!JSON_NODE_HOLDS_OBJECT(json_parser_get_root(parser))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "NameGen.txt: the root is not an object of banks");
		return NULL;
	}
	root = json_node_get_object(json_parser_get_root(parser));

	self = (LfNamegenFile *)g_object_new(LF_TYPE_NAMEGEN_FILE, NULL);
	for (b = 0; b < LF_NAME_BANK_COUNT; b++) {
		if (!json_object_has_member(root, dfu_bank_names[b]))
			continue;
		if (!read_dfu_bank(self, b, json_object_get_member(root, dfu_bank_names[b]), error))
			return NULL;
	}
	fill_empty(self);
	return (LfNamegenFile *)g_steal_pointer(&self);
}

LfNamegenFile *
lf_namegen_file_new_overlay(
	LfNamegenFile *base,
	LfNamegenFile *top
){
	LfNamegenFile *self;
	guint b;
	guint s;

	g_return_val_if_fail(LF_IS_NAMEGEN_FILE(base), NULL);
	g_return_val_if_fail(LF_IS_NAMEGEN_FILE(top), NULL);

	self = (LfNamegenFile *)g_object_new(LF_TYPE_NAMEGEN_FILE, NULL);
	for (b = 0; b < LF_NAME_BANK_COUNT; b++) {
		LfNamegenFile *from;

		from = lf_namegen_file_get_set_count(top, (LfNameBank)b) > 0 ? top : base;
		for (s = 0; s < LF_NAMEGEN_SETS_PER_BANK; s++)
			self->parts[b][s] = g_strdupv(from->parts[b][s]);
	}
	return self;
}
