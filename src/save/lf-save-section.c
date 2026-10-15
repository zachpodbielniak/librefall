/*
 * lf-save-section.c - one save game section as an LrgSaveable
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.6 (save).  See lf-save-section-private.h for the file layout of a
 * section and why the save vfunc never fails.
 */

#include "librefall.h"
#include "save/lf-save-section-private.h"

struct _LfSaveSection {
	GObject       parent_instance;

	gchar        *name;
	GVariantType *type;
	GVariant     *state;     /* owned, nullable */
};

static void lf_save_section_saveable_init(LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfSaveSection, lf_save_section, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LRG_TYPE_SAVEABLE, lf_save_section_saveable_init))

/* the YAML keys inside a section */
#define SECTION_KEY_TYPE  "type"
#define SECTION_KEY_STATE "state"

/* --- LrgSaveable --- */

static const gchar *
section_get_save_id(LrgSaveable *saveable)
{
	return LF_SAVE_SECTION(saveable)->name;
}

/*
 * section_save:
 * Prints the prepared state; a section without one writes its type and
 * an empty state of it, so every section of a file parses.
 */
static gboolean
section_save(
	LrgSaveable     *saveable,
	LrgSaveContext  *context,
	GError         **error
){
	LfSaveSection *self;
	g_autofree gchar *text = NULL;
	g_autofree gchar *type = NULL;

	(void)error;
	self = LF_SAVE_SECTION(saveable);
	type = g_variant_type_dup_string(self->type);
	if (self->state != NULL) {
		text = g_variant_print(self->state, TRUE);
	} else {
		g_autoptr(GVariant) empty = NULL;

		/* only containers have an obvious empty value; others print "" */
		empty = g_variant_type_is_array(self->type) ?
		        g_variant_ref_sink(g_variant_new_array(g_variant_type_element(self->type),
		                                               NULL, 0)) : NULL;
		text = empty != NULL ? g_variant_print(empty, TRUE) : g_strdup("");
	}
	lrg_save_context_write_string(context, SECTION_KEY_TYPE, type);
	lrg_save_context_write_string(context, SECTION_KEY_STATE, text);
	return TRUE;
}

/* LrgSaveManager's load path: parse only (the game is restored later) */
static gboolean
section_load(
	LrgSaveable     *saveable,
	LrgSaveContext  *context,
	GError         **error
){
	return lf_save_section_parse(LF_SAVE_SECTION(saveable), context, error);
}

static void
lf_save_section_saveable_init(LrgSaveableInterface *iface)
{
	iface->get_save_id = section_get_save_id;
	iface->save = section_save;
	iface->load = section_load;
}

/* --- GObject --- */

static void
lf_save_section_finalize(GObject *object)
{
	LfSaveSection *self;

	self = LF_SAVE_SECTION(object);
	g_free(self->name);
	g_variant_type_free(self->type);
	g_clear_pointer(&self->state, g_variant_unref);
	G_OBJECT_CLASS(lf_save_section_parent_class)->finalize(object);
}

static void
lf_save_section_class_init(LfSaveSectionClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_save_section_finalize;
}

static void
lf_save_section_init(LfSaveSection *self)
{
	(void)self;
}

/* --- API --- */

LfSaveSection *
lf_save_section_new(
	const gchar        *name,
	const GVariantType *type
){
	LfSaveSection *self;

	g_return_val_if_fail(name != NULL, NULL);
	g_return_val_if_fail(type != NULL && g_variant_type_is_definite(type), NULL);

	self = (LfSaveSection *)g_object_new(LF_TYPE_SAVE_SECTION, NULL);
	self->name = g_strdup(name);
	self->type = g_variant_type_copy(type);
	return self;
}

const gchar *
lf_save_section_get_name(LfSaveSection *self)
{
	g_return_val_if_fail(LF_IS_SAVE_SECTION(self), NULL);

	return self->name;
}

const GVariantType *
lf_save_section_get_state_type(LfSaveSection *self)
{
	g_return_val_if_fail(LF_IS_SAVE_SECTION(self), NULL);

	return self->type;
}

void
lf_save_section_set_state(
	LfSaveSection *self,
	GVariant      *state
){
	g_return_if_fail(LF_IS_SAVE_SECTION(self));
	g_return_if_fail(state == NULL || g_variant_is_of_type(state, self->type));

	if (state != NULL)
		g_variant_ref_sink(state);
	g_clear_pointer(&self->state, g_variant_unref);
	self->state = state;
}

GVariant *
lf_save_section_get_state(LfSaveSection *self)
{
	g_return_val_if_fail(LF_IS_SAVE_SECTION(self), NULL);

	return self->state;
}

/*
 * lf_save_section_parse:
 * The recorded type must equal the expected one (a section written by a
 * different format is refused rather than coerced); the text must parse
 * as that type in full.
 */
gboolean
lf_save_section_parse(
	LfSaveSection   *self,
	LrgSaveContext  *context,
	GError         **error
){
	g_autoptr(GError) parse_error = NULL;
	g_autofree gchar *expected = NULL;
	const gchar *type;
	const gchar *text;
	GVariant *state;

	g_return_val_if_fail(LF_IS_SAVE_SECTION(self), FALSE);
	g_return_val_if_fail(LRG_IS_SAVE_CONTEXT(context), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	expected = g_variant_type_dup_string(self->type);
	type = lrg_save_context_read_string(context, SECTION_KEY_TYPE, NULL);
	text = lrg_save_context_read_string(context, SECTION_KEY_STATE, NULL);
	if (type == NULL || text == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "save section \"%s\" lacks its \"%s\" or \"%s\" key", self->name,
		            SECTION_KEY_TYPE, SECTION_KEY_STATE);
		return FALSE;
	}
	if (g_strcmp0(type, expected) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "save section \"%s\" has type %s, expected %s", self->name, type, expected);
		return FALSE;
	}

	state = g_variant_parse(self->type, text, NULL, NULL, &parse_error);
	if (state == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "save section \"%s\" does not parse: %s", self->name, parse_error->message);
		return FALSE;
	}
	g_clear_pointer(&self->state, g_variant_unref);
	self->state = state;    /* g_variant_parse() returns a full, non-floating reference */
	return TRUE;
}
