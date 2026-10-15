/*
 * lf-faction-file.c - Daggerfall FACTION.TXT faction tree reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/FactionFile.cs
 * (ParseFactions, ParseFactionData, ParseFlat, CountPrecedingTabs,
 * RelinkChildren, GetFlatData)
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * Format (DOS text):
 *   ; comment                 lines starting with ';' are skipped
 *   <tabs>#id                 a line containing '#' starts a faction;
 *                             its leading tabs give the tree depth
 *   <tabs>tag: value          fields; "tag value" is accepted when the
 *                             colon is missing (the shipped file has one)
 */

#include "librefall.h"
#include "formats/lf-text-lines-private.h"

#include <string.h>

G_DEFINE_BOXED_TYPE(LfFactionData, lf_faction_data, lf_faction_data_copy, lf_faction_data_free)

LfFactionData *
lf_faction_data_copy(const LfFactionData *data)
{
	LfFactionData *copy;

	g_return_val_if_fail(data != NULL, NULL);

	copy = g_new0(LfFactionData, 1);
	*copy = *data;
	copy->name = g_strdup(data->name);
	return copy;
}

void
lf_faction_data_free(LfFactionData *data)
{
	if (data == NULL)
		return;
	g_free(data->name);
	g_free(data);
}

/* FlatData: the archive is in the high bits, the record in the low 7 */
gint
lf_faction_flat_archive(gint flat)
{
	return flat >> 7;
}

gint
lf_faction_flat_record(gint flat)
{
	return flat & 0x7f;
}

struct _LfFactionFile {
	GObject     parent_instance;

	GPtrArray  *factions;   /* LfFactionData, file order */
	GHashTable *by_id;      /* id -> LfFactionData (borrowed) */
	GHashTable *by_name;    /* name -> id + 1, first occurrence wins */
};

G_DEFINE_FINAL_TYPE(LfFactionFile, lf_faction_file, G_TYPE_OBJECT)

static void
lf_faction_file_finalize(GObject *object)
{
	LfFactionFile *self;

	self = LF_FACTION_FILE(object);
	g_clear_pointer(&self->by_id, g_hash_table_unref);
	g_clear_pointer(&self->by_name, g_hash_table_unref);
	g_clear_pointer(&self->factions, g_ptr_array_unref);

	G_OBJECT_CLASS(lf_faction_file_parent_class)->finalize(object);
}

static void
lf_faction_file_class_init(LfFactionFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_faction_file_finalize;
}

static void
lf_faction_file_init(LfFactionFile *self)
{
	self->factions = g_ptr_array_new_with_free_func((GDestroyNotify)lf_faction_data_free);
	self->by_id = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->by_name = g_hash_table_new(g_str_hash, g_str_equal);
}

/* --- field parsing --- */

static gboolean
parse_value(
	const gchar    *value,
	const gchar    *tag,
	LfFactionData  *f,
	gint           *out,
	GError        **error
){
	if (!lf_text_parse_int(value, out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "FACTION.TXT faction #%d: %s value '%s' is not a number", f->id, tag, value);
		return FALSE;
	}
	return TRUE;
}

/*
 * parse_flat:
 * "archive record" packs to archive << 7 | record; a single field means
 * no flat (0); anything else is an error.
 */
static gboolean
parse_flat(
	const gchar    *value,
	LfFactionData  *f,
	gint           *out,
	GError        **error
){
	g_auto(GStrv) fields = NULL;
	gint archive;
	gint record;

	fields = lf_text_split_whitespace(value);
	*out = 0;
	if (g_strv_length(fields) == 1)
		return TRUE;
	if (g_strv_length(fields) != 2 ||
	    !lf_text_parse_int(fields[0], &archive) || !lf_text_parse_int(fields[1], &record)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "FACTION.TXT faction #%d: invalid flat '%s'", f->id, value);
		return FALSE;
	}
	*out = (gint)((guint)archive << 7) + record;
	return TRUE;
}

/* stores @value in the next free slot of up to three; FALSE when full */
static gboolean
add_slot(
	gint  *slots[3],
	guint *used,
	gint   value
){
	if (*used >= 3)
		return FALSE;
	*slots[*used] = value;
	(*used)++;
	return TRUE;
}

/*
 * parse_block:
 * ParseFactionData(): the '#' line sets the id, every other non-blank
 * line is "tag: value" (or "tag value").  Unknown tags are errors as in
 * DFU.
 */
static gboolean
parse_block(
	GPtrArray      *block,
	LfFactionData  *f,
	GError        **error
){
	gint *allies[3];
	gint *enemies[3];
	guint ally_count;
	guint enemy_count;
	guint flat_count;
	guint i;

	allies[0] = &f->ally1;
	allies[1] = &f->ally2;
	allies[2] = &f->ally3;
	enemies[0] = &f->enemy1;
	enemies[1] = &f->enemy2;
	enemies[2] = &f->enemy3;
	ally_count = 0;
	enemy_count = 0;
	flat_count = 0;

	for (i = 0; i < block->len; i++) {
		const gchar *line;
		g_auto(GStrv) parts = NULL;
		g_autofree gchar *trimmed = NULL;
		g_autofree gchar *tag = NULL;
		g_autofree gchar *value = NULL;
		gint number;

		line = (const gchar *)g_ptr_array_index(block, i);

		/* the id line: the text after the first '#' */
		if (strchr(line, '#') != NULL) {
			g_autofree gchar *id_text = NULL;

			parts = g_strsplit(line, "#", 3);
			id_text = lf_text_trim(parts[1]);
			if (!lf_text_parse_int(id_text, &f->id)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "FACTION.TXT: invalid faction id line '%s'", line);
				return FALSE;
			}
			continue;
		}

		trimmed = lf_text_trim(line);
		if (trimmed[0] == '\0')
			continue;

		/* "tag: value", falling back to a single-space split */
		parts = g_strsplit(line, ":", -1);
		if (g_strv_length(parts) != 2) {
			g_strfreev(parts);
			parts = g_strsplit(line, " ", -1);
			if (g_strv_length(parts) != 2) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "FACTION.TXT faction #%d: invalid tag format '%s'", f->id, trimmed);
				return FALSE;
			}
		}
		{
			g_autofree gchar *raw_tag = NULL;

			raw_tag = lf_text_trim(parts[0]);
			tag = g_ascii_strdown(raw_tag, -1);
		}
		value = lf_text_trim(parts[1]);

		if (g_strcmp0(tag, "name") == 0) {
			g_free(f->name);
			f->name = g_steal_pointer(&value);
		} else if (g_strcmp0(tag, "flat") == 0) {
			if (!parse_flat(value, f, &number, error))
				return FALSE;
			if (number > 0) {
				/* one flat serves both sexes; a second is the female one */
				if (flat_count == 0) {
					f->flat1 = number;
					f->flat2 = number;
				} else if (flat_count == 1) {
					f->flat2 = number;
				} else {
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
					            "FACTION.TXT faction #%d: too many flats", f->id);
					return FALSE;
				}
				flat_count++;
			}
		} else {
			if (!parse_value(value, tag, f, &number, error))
				return FALSE;

			if (g_strcmp0(tag, "rep") == 0) {
				f->rep = number;
			} else if (g_strcmp0(tag, "summon") == 0) {
				f->summon = number;
			} else if (g_strcmp0(tag, "region") == 0) {
				/* 1-based in the file, 0-based in memory (classic does the same) */
				f->region = number != -1 ? number - 1 : number;
			} else if (g_strcmp0(tag, "type") == 0) {
				f->type = number;
			} else if (g_strcmp0(tag, "power") == 0) {
				f->power = number;
			} else if (g_strcmp0(tag, "flags") == 0) {
				f->flags |= number;
			} else if (g_strcmp0(tag, "ruler") == 0) {
				f->ruler = number;
			} else if (g_strcmp0(tag, "face") == 0) {
				f->face = number;
			} else if (g_strcmp0(tag, "race") == 0) {
				f->race = number;
			} else if (g_strcmp0(tag, "sgroup") == 0) {
				f->sgroup = number;
			} else if (g_strcmp0(tag, "ggroup") == 0) {
				f->ggroup = number;
			} else if (g_strcmp0(tag, "minf") == 0) {
				f->minf = number;
			} else if (g_strcmp0(tag, "maxf") == 0) {
				f->maxf = number;
			} else if (g_strcmp0(tag, "vam") == 0) {
				f->vam = number;
			} else if (g_strcmp0(tag, "rank") == 0) {
				f->rank = number;
			} else if (g_strcmp0(tag, "ally") == 0) {
				if (!add_slot(allies, &ally_count, number)) {
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
					            "FACTION.TXT faction #%d: too many allies", f->id);
					return FALSE;
				}
			} else if (g_strcmp0(tag, "enemy") == 0) {
				if (!add_slot(enemies, &enemy_count, number)) {
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
					            "FACTION.TXT faction #%d: too many enemies", f->id);
					return FALSE;
				}
			} else {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "FACTION.TXT faction #%d: unexpected tag '%s'", f->id, tag);
				return FALSE;
			}
		}
	}
	return TRUE;
}

static guint
count_leading_tabs(const gchar *line)
{
	guint n;

	n = 0;
	while (line[n] == '\t')
		n++;
	return n;
}

/* TRUE when every line of @block is whitespace */
static gboolean
block_is_blank(GPtrArray *block)
{
	guint i;

	for (i = 0; i < block->len; i++) {
		g_autofree gchar *trimmed = NULL;

		trimmed = lf_text_trim((const gchar *)g_ptr_array_index(block, i));
		if (trimmed[0] != '\0')
			return FALSE;
	}
	return TRUE;
}

/*
 * split_blocks:
 * ParseFactions() first pass: skip ';' and empty lines, start a new
 * block at every line containing '#'.
 */
static GPtrArray *
split_blocks(GPtrArray *lines)
{
	GPtrArray *blocks;
	GPtrArray *current;
	guint i;

	blocks = g_ptr_array_new_with_free_func((GDestroyNotify)g_ptr_array_unref);
	current = g_ptr_array_new();
	for (i = 0; i < lines->len; i++) {
		const gchar *line;

		line = (const gchar *)g_ptr_array_index(lines, i);
		if (line[0] == ';' || line[0] == '\0')
			continue;
		if (strchr(line, '#') != NULL) {
			if (current->len > 0)
				g_ptr_array_add(blocks, current);
			else
				g_ptr_array_unref(current);
			current = g_ptr_array_new();
		}
		g_ptr_array_add(current, (gpointer)line);
	}
	if (current->len > 0)
		g_ptr_array_add(blocks, current);
	else
		g_ptr_array_unref(current);
	return blocks;
}

/*
 * parse:
 * ParseFactions() second pass.  The parent is the top of a stack that
 * grows by one (the previous faction) whenever the indentation
 * increases and shrinks to the new depth when it decreases.  DFU would
 * crash on a block with content but no id line and on a resolved id
 * that collides again; both are errors here.
 */
static gboolean
parse(
	LfFactionFile  *self,
	GBytes         *bytes,
	GError        **error
){
	g_autoptr(GPtrArray) lines = NULL;
	g_autoptr(GPtrArray) blocks = NULL;
	g_autoptr(GArray) parents = NULL;
	guint last_tabs;
	gint previous_id;
	gint resolver_id;
	guint i;

	lines = lf_text_lines_split(bytes);
	blocks = split_blocks(lines);
	parents = g_array_new(FALSE, FALSE, sizeof(gint));

	last_tabs = 0;
	previous_id = 0;
	resolver_id = LF_FACTION_FIRST_RESOLVED_ID;
	for (i = 0; i < blocks->len; i++) {
		g_autoptr(LfFactionData) f = NULL;
		GPtrArray *block;
		const gchar *first;
		gpointer key;
		guint tabs;

		block = (GPtrArray *)g_ptr_array_index(blocks, i);
		first = (const gchar *)g_ptr_array_index(block, 0);
		if (strchr(first, '#') == NULL) {
			if (block_is_blank(block))
				continue;
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "FACTION.TXT: data before the first faction id: '%s'", first);
			return FALSE;
		}

		/* parent from indentation */
		tabs = count_leading_tabs(first);
		if (tabs > last_tabs)
			g_array_append_val(parents, previous_id);
		else if (tabs < last_tabs && parents->len > tabs)
			g_array_set_size(parents, tabs);
		last_tabs = tabs;

		f = g_new0(LfFactionData, 1);
		if (parents->len > 0)
			f->parent = g_array_index(parents, gint, parents->len - 1);
		if (!parse_block(block, f, error))
			return FALSE;

		/* the shipped file repeats ids; later copies get fresh ones */
		key = GINT_TO_POINTER(f->id);
		if (g_hash_table_contains(self->by_id, key)) {
			f->id = resolver_id++;
			key = GINT_TO_POINTER(f->id);
			if (g_hash_table_contains(self->by_id, key)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "FACTION.TXT: resolved duplicate id %d is also taken", f->id);
				return FALSE;
			}
		}

		if (f->name != NULL && !g_hash_table_contains(self->by_name, f->name))
			g_hash_table_insert(self->by_name, f->name, GINT_TO_POINTER(f->id));
		g_hash_table_insert(self->by_id, key, f);
		previous_id = f->id;
		g_ptr_array_add(self->factions, g_steal_pointer(&f));
	}
	return TRUE;
}

LfFactionFile *
lf_faction_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfFactionFile) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfFactionFile *)g_object_new(LF_TYPE_FACTION_FILE, NULL);
	if (!parse(self, bytes, error))
		return NULL;
	return (LfFactionFile *)g_steal_pointer(&self);
}

LfFactionFile *
lf_faction_file_new_from_file(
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
	return lf_faction_file_new_from_bytes(bytes, error);
}

guint
lf_faction_file_get_count(LfFactionFile *self)
{
	g_return_val_if_fail(LF_IS_FACTION_FILE(self), 0);
	return self->factions->len;
}

const LfFactionData *
lf_faction_file_get_faction(
	LfFactionFile *self,
	guint          index
){
	g_return_val_if_fail(LF_IS_FACTION_FILE(self), NULL);
	if (index >= self->factions->len)
		return NULL;
	return (const LfFactionData *)g_ptr_array_index(self->factions, index);
}

const LfFactionData *
lf_faction_file_lookup(
	LfFactionFile *self,
	gint           id
){
	g_return_val_if_fail(LF_IS_FACTION_FILE(self), NULL);
	return (const LfFactionData *)g_hash_table_lookup(self->by_id, GINT_TO_POINTER(id));
}

gint
lf_faction_file_lookup_name(
	LfFactionFile *self,
	const gchar   *name
){
	gpointer value;

	g_return_val_if_fail(LF_IS_FACTION_FILE(self), -1);
	g_return_val_if_fail(name != NULL, -1);

	if (!g_hash_table_lookup_extended(self->by_name, name, NULL, &value))
		return -1;
	return GPOINTER_TO_INT(value);
}

/*
 * RelinkChildren() links a faction to its parent only when the parent
 * exists.  A faction is never its own child here (DFU would list a
 * root faction #0 under itself).
 */
GArray *
lf_faction_file_get_children(
	LfFactionFile *self,
	gint           id
){
	GArray *children;
	guint i;

	g_return_val_if_fail(LF_IS_FACTION_FILE(self), NULL);

	children = g_array_new(FALSE, FALSE, sizeof(gint));
	if (lf_faction_file_lookup(self, id) == NULL)
		return children;
	for (i = 0; i < self->factions->len; i++) {
		const LfFactionData *f;

		f = (const LfFactionData *)g_ptr_array_index(self->factions, i);
		if (f->parent == id && f->id != id)
			g_array_append_val(children, f->id);
	}
	return children;
}
