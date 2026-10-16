/*
 * lf-spellbook.c - the spells an entity knows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity keeps the spell list in DaggerfallEntity (AddSpell,
 * DeleteSpell, GetSpells; MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop).  The list holds references to bundle settings; saves store
 * each with lf_effect_bundle_settings_save_state().
 */

#include "librefall.h"

#include <string.h>

struct _LfSpellbook {
	GObject    parent_instance;

	GPtrArray *spells;   /* LfEffectBundleSettings, owned references */
};

G_DEFINE_FINAL_TYPE(LfSpellbook, lf_spellbook, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_spellbook_finalize(GObject *object)
{
	g_ptr_array_unref(LF_SPELLBOOK(object)->spells);
	G_OBJECT_CLASS(lf_spellbook_parent_class)->finalize(object);
}

static void
lf_spellbook_class_init(LfSpellbookClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_spellbook_finalize;

	/* LfSpellbook::changed (documented in the header) */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_spellbook_init(LfSpellbook *self)
{
	self->spells = g_ptr_array_new_with_free_func((GDestroyNotify)lf_effect_bundle_settings_unref);
}

LfSpellbook *
lf_spellbook_new(void)
{
	return (LfSpellbook *)g_object_new(LF_TYPE_SPELLBOOK, NULL);
}

guint
lf_spellbook_get_count(LfSpellbook *self)
{
	g_return_val_if_fail(LF_IS_SPELLBOOK(self), 0);

	return self->spells->len;
}

LfEffectBundleSettings *
lf_spellbook_get_spell(
	LfSpellbook *self,
	guint        index
){
	g_return_val_if_fail(LF_IS_SPELLBOOK(self), NULL);

	if (index >= self->spells->len)
		return NULL;
	return (LfEffectBundleSettings *)g_ptr_array_index(self->spells, index);
}

void
lf_spellbook_add_spell(
	LfSpellbook            *self,
	LfEffectBundleSettings *spell
){
	g_return_if_fail(LF_IS_SPELLBOOK(self));
	g_return_if_fail(spell != NULL);

	g_ptr_array_add(self->spells, lf_effect_bundle_settings_ref(spell));
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

gboolean
lf_spellbook_remove_spell(
	LfSpellbook *self,
	guint        index
){
	g_return_val_if_fail(LF_IS_SPELLBOOK(self), FALSE);

	if (index >= self->spells->len)
		return FALSE;
	g_ptr_array_remove_index(self->spells, index);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return TRUE;
}

gboolean
lf_spellbook_move_spell(
	LfSpellbook *self,
	guint        from,
	guint        to
){
	gpointer spell;

	g_return_val_if_fail(LF_IS_SPELLBOOK(self), FALSE);

	if (from >= self->spells->len)
		return FALSE;
	spell = g_ptr_array_steal_index(self->spells, from);
	to = MIN(to, self->spells->len);
	g_ptr_array_insert(self->spells, (gint)to, spell);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return TRUE;
}

gint
lf_spellbook_find(
	LfSpellbook *self,
	const gchar *name
){
	guint i;

	g_return_val_if_fail(LF_IS_SPELLBOOK(self), -1);
	g_return_val_if_fail(name != NULL, -1);

	for (i = 0; i < self->spells->len; i++) {
		const LfEffectBundleSettings *spell;

		spell = (const LfEffectBundleSettings *)g_ptr_array_index(self->spells, i);
		if (spell->name != NULL && g_ascii_strcasecmp(spell->name, name) == 0)
			return (gint)i;
	}
	return -1;
}

gint
lf_spellbook_find_standard(
	LfSpellbook *self,
	gint         spell_id
){
	guint i;

	g_return_val_if_fail(LF_IS_SPELLBOOK(self), -1);

	for (i = 0; i < self->spells->len; i++) {
		const LfEffectBundleSettings *spell;

		spell = (const LfEffectBundleSettings *)g_ptr_array_index(self->spells, i);
		if (spell->standard_spell_index >= 0 && spell->standard_spell_index == spell_id)
			return (gint)i;
	}
	return -1;
}

void
lf_spellbook_clear(LfSpellbook *self)
{
	g_return_if_fail(LF_IS_SPELLBOOK(self));

	if (self->spells->len == 0)
		return;
	g_ptr_array_set_size(self->spells, 0);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

GVariant *
lf_spellbook_save_state(LfSpellbook *self)
{
	GVariantBuilder builder;
	guint i;

	g_return_val_if_fail(LF_IS_SPELLBOOK(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < self->spells->len; i++) {
		g_autoptr(GVariant) spell = NULL;

		spell = lf_effect_bundle_settings_save_state(
			(const LfEffectBundleSettings *)g_ptr_array_index(self->spells, i));
		g_variant_builder_add_value(&builder, spell);
	}
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* every spell is parsed before the list is replaced */
gboolean
lf_spellbook_restore_state(
	LfSpellbook  *self,
	GVariant     *state,
	GError      **error
){
	g_autoptr(GPtrArray) spells = NULL;
	gsize i;

	g_return_val_if_fail(LF_IS_SPELLBOOK(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE("aa{sv}"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "spellbook state: expected aa{sv}, got %s", g_variant_get_type_string(state));
		return FALSE;
	}
	spells = g_ptr_array_new_with_free_func((GDestroyNotify)lf_effect_bundle_settings_unref);
	for (i = 0; i < g_variant_n_children(state); i++) {
		g_autoptr(GVariant) child = NULL;
		LfEffectBundleSettings *spell;

		child = g_variant_get_child_value(state, i);
		spell = lf_effect_bundle_settings_new_from_state(child, error);
		if (spell == NULL)
			return FALSE;
		g_ptr_array_add(spells, spell);
	}
	g_ptr_array_set_size(self->spells, 0);
	for (i = 0; i < spells->len; i++)
		g_ptr_array_add(self->spells, lf_effect_bundle_settings_ref(
			(LfEffectBundleSettings *)g_ptr_array_index(spells, i)));
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return TRUE;
}
