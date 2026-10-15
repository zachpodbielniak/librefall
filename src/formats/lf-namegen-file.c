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
 * that conversion (bank order, set counts, part counts).
 *
 * File layout:
 *   per bank (11): u32 offset[6], u32 count[6]     (48 bytes each)
 *   parts: count[s] fixed 10-byte NUL-padded strings at offset[s]
 *   an unused set has offset 0 and count 0
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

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
