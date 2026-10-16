/*
 * lf-classic-saves.c - the classic Daggerfall SAVE0..SAVE5 directories
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's API/Save/SaveGames.cs and SaveImage.cs
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity).  DFU also reads
 * MAPSAVE.SAV, RUMOR.DAT and BIO.DAT; those feed systems that arrive in
 * later milestones (map discovery M8, rumours M6) and are not read here.
 */

#include "librefall.h"
#include "save/classic/lf-classic-saves.h"

#include <string.h>

#define SAVE_TREE_FILE  "SAVETREE.DAT"
#define SAVE_VARS_FILE  "SAVEVARS.DAT"
#define SAVE_NAME_FILE  "SAVENAME.TXT"
#define SAVE_IMAGE_FILE "IMAGE.RAW"

struct _LfClassicSave {
	GObject             parent_instance;

	gchar              *dir;
	gint                slot;
	gchar              *name;
	LfClassicSaveTree  *tree;
	LfClassicSaveVars  *vars;
	GBytes             *image;
};

G_DEFINE_FINAL_TYPE(LfClassicSave, lf_classic_save, G_TYPE_OBJECT)

static void
lf_classic_save_finalize(GObject *object)
{
	LfClassicSave *self;

	self = LF_CLASSIC_SAVE(object);
	g_free(self->dir);
	g_free(self->name);
	g_clear_object(&self->tree);
	g_clear_object(&self->vars);
	g_clear_pointer(&self->image, g_bytes_unref);

	G_OBJECT_CLASS(lf_classic_save_parent_class)->finalize(object);
}

static void
lf_classic_save_class_init(LfClassicSaveClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_classic_save_finalize;
}

static void
lf_classic_save_init(LfClassicSave *self)
{
	self->slot = -1;
}

/* the SAVEn directory of @slot below @saves_dir, any case */
static gchar *
slot_dir(
	const gchar *saves_dir,
	guint        slot
){
	g_autofree gchar *name = NULL;

	name = g_strdup_printf("SAVE%u", slot);
	return lf_fs_find_child_ci(saves_dir, name);
}

/* TRUE when @dir holds the two files DFU requires of a used slot */
static gboolean
slot_is_used(const gchar *dir)
{
	g_autofree gchar *tree = NULL;
	g_autofree gchar *image = NULL;

	tree = lf_fs_find_child_ci(dir, SAVE_TREE_FILE);
	image = lf_fs_find_child_ci(dir, SAVE_IMAGE_FILE);
	return tree != NULL && image != NULL;
}

gchar *
lf_classic_saves_find_dir(const gchar *arena2)
{
	g_autofree gchar *parent = NULL;
	guint slot;

	g_return_val_if_fail(arena2 != NULL, NULL);

	parent = g_path_get_dirname(arena2);
	for (slot = 0; slot < LF_CLASSIC_SAVE_SLOTS; slot++) {
		g_autofree gchar *dir = NULL;

		dir = slot_dir(parent, slot);
		if (dir != NULL && g_file_test(dir, G_FILE_TEST_IS_DIR))
			return g_steal_pointer(&parent);
	}
	return NULL;
}

GArray *
lf_classic_saves_list(const gchar *saves_dir)
{
	GArray *slots;
	guint slot;

	g_return_val_if_fail(saves_dir != NULL, NULL);

	slots = g_array_new(FALSE, FALSE, sizeof(guint));
	for (slot = 0; slot < LF_CLASSIC_SAVE_SLOTS; slot++) {
		g_autofree gchar *dir = NULL;

		dir = slot_dir(saves_dir, slot);
		if (dir != NULL && slot_is_used(dir))
			g_array_append_val(slots, slot);
	}
	return slots;
}

LfClassicSave *
lf_classic_save_open(
	const gchar  *saves_dir,
	guint         slot,
	GError      **error
){
	g_autofree gchar *dir = NULL;

	g_return_val_if_fail(saves_dir != NULL, NULL);

	if (slot >= LF_CLASSIC_SAVE_SLOTS) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "classic save slots are 0..%d, not %u",
		            LF_CLASSIC_SAVE_SLOTS - 1, slot);
		return NULL;
	}
	dir = slot_dir(saves_dir, slot);
	if (dir == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s has no SAVE%u directory", saves_dir,
		            slot);
		return NULL;
	}
	return lf_classic_save_open_dir(dir, error);
}

/* reads the optional @file of @dir; NULL when missing or unreadable */
static GBytes *
read_optional(
	const gchar *dir,
	const gchar *file
){
	g_autofree gchar *path = NULL;
	gchar *contents;
	gsize length;

	path = lf_fs_find_child_ci(dir, file);
	if (path == NULL || !g_file_get_contents(path, &contents, &length, NULL))
		return NULL;
	return g_bytes_new_take(contents, length);
}

/* the slot number of a SAVE<digit> directory name, -1 otherwise */
static gint
slot_of(const gchar *dir)
{
	g_autofree gchar *base = NULL;

	base = g_path_get_basename(dir);
	if (strlen(base) == 5 && g_ascii_strncasecmp(base, "SAVE", 4) == 0 &&
	    g_ascii_isdigit(base[4]))
		return base[4] - '0';
	return -1;
}

LfClassicSave *
lf_classic_save_open_dir(
	const gchar  *save_dir,
	GError      **error
){
	g_autoptr(LfClassicSave) self = NULL;
	g_autoptr(GBytes) name = NULL;
	g_autofree gchar *tree_path = NULL;
	g_autofree gchar *vars_path = NULL;
	GBytes *image;

	g_return_val_if_fail(save_dir != NULL, NULL);

	/* --- the two required files --- */
	tree_path = lf_fs_find_child_ci(save_dir, SAVE_TREE_FILE);
	if (tree_path == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s has no %s (an empty slot)",
		            save_dir, SAVE_TREE_FILE);
		return NULL;
	}
	vars_path = lf_fs_find_child_ci(save_dir, SAVE_VARS_FILE);
	if (vars_path == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s has no %s", save_dir,
		            SAVE_VARS_FILE);
		return NULL;
	}
	self = (LfClassicSave *)g_object_new(LF_TYPE_CLASSIC_SAVE, NULL);
	self->dir = g_strdup(save_dir);
	self->slot = slot_of(save_dir);
	self->tree = lf_classic_save_tree_new_from_file(tree_path, error);
	if (self->tree == NULL) {
		g_prefix_error(error, "%s: ", tree_path);
		return NULL;
	}
	self->vars = lf_classic_save_vars_new_from_file(vars_path, error);
	if (self->vars == NULL) {
		g_prefix_error(error, "%s: ", vars_path);
		return NULL;
	}

	/* --- name (C string) and picture (80x50 bytes) --- */
	name = read_optional(save_dir, SAVE_NAME_FILE);
	if (name != NULL) {
		const gchar *text;
		gsize length;
		gsize used;

		text = (const gchar *)g_bytes_get_data(name, &length);
		for (used = 0; used < length && text[used] != '\0'; used++)
			;
		self->name = g_convert(text, (gssize)used, "UTF-8", "ISO-8859-1", NULL, NULL, NULL);
	}
	if (self->name == NULL)
		self->name = g_strdup("");
	g_strchomp(self->name);
	image = read_optional(save_dir, SAVE_IMAGE_FILE);
	if (image != NULL &&
	    g_bytes_get_size(image) >= LF_CLASSIC_SAVE_IMAGE_WIDTH * LF_CLASSIC_SAVE_IMAGE_HEIGHT) {
		self->image = g_bytes_new_from_bytes(image, 0,
		                                     LF_CLASSIC_SAVE_IMAGE_WIDTH *
		                                     LF_CLASSIC_SAVE_IMAGE_HEIGHT);
	}
	if (image != NULL)
		g_bytes_unref(image);
	return (LfClassicSave *)g_steal_pointer(&self);
}

gint
lf_classic_save_get_slot(LfClassicSave *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE(self), -1);

	return self->slot;
}

const gchar *
lf_classic_save_get_dir(LfClassicSave *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE(self), NULL);

	return self->dir;
}

const gchar *
lf_classic_save_get_name(LfClassicSave *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE(self), NULL);

	return self->name;
}

LfClassicSaveTree *
lf_classic_save_get_tree(LfClassicSave *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE(self), NULL);

	return self->tree;
}

LfClassicSaveVars *
lf_classic_save_get_vars(LfClassicSave *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE(self), NULL);

	return self->vars;
}

GBytes *
lf_classic_save_get_image(LfClassicSave *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_SAVE(self), NULL);

	return self->image;
}
