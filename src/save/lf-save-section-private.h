/*
 * lf-save-section-private.h - one save game section as an LrgSaveable
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.6 (save).  Not installed and not introspected: libregnum types
 * never appear in librefall's public headers.
 *
 * LfSaveGame writes a slot through libregnum's LrgSaveManager, which
 * asks every registered LrgSaveable to write its section.  An
 * LfSaveSection is the bridge between that and librefall's GVariant
 * states: before a save the save game hands each section the state it
 * collected (lf_save_section_set_state()); the section's save vfunc
 * prints it into the YAML section as two strings,
 *
 *   type:  the GVariant type string ("a{sv}")
 *   state: g_variant_print(state, TRUE)
 *
 * which keeps save files readable and diffable.  Its load vfunc parses
 * them back, checks the type against the expected one and keeps the
 * result (lf_save_section_get_state()); it never touches the game, so
 * a whole file can be checked before anything is restored.
 *
 * The save vfunc cannot fail (LrgSaveManager aborts the process on a
 * failing saveable): every state is produced before the manager runs.
 */

#ifndef LF_SAVE_SECTION_PRIVATE_H
#define LF_SAVE_SECTION_PRIVATE_H

#include "librefall.h"

#include <libregnum.h>

G_BEGIN_DECLS

#define LF_TYPE_SAVE_SECTION (lf_save_section_get_type())

G_DECLARE_FINAL_TYPE(LfSaveSection, lf_save_section, LF, SAVE_SECTION, GObject)

/*
 * lf_save_section_new:
 * A section named @name (the YAML key and LrgSaveable save id) whose
 * state has type @type.
 */
G_GNUC_INTERNAL LfSaveSection *
lf_save_section_new(
	const gchar        *name,
	const GVariantType *type
);

/* the section's name (transfer none) */
G_GNUC_INTERNAL const gchar *
lf_save_section_get_name(LfSaveSection *self);

/* the expected state type (transfer none) */
G_GNUC_INTERNAL const GVariantType *
lf_save_section_get_state_type(LfSaveSection *self);

/*
 * lf_save_section_set_state:
 * The state the next save writes (a reference is taken; floating
 * references are sunk), or NULL to forget it.  @state must have the
 * section's type.
 */
G_GNUC_INTERNAL void
lf_save_section_set_state(
	LfSaveSection *self,
	GVariant      *state
);

/* the state set or loaded last, NULL without one (transfer none) */
G_GNUC_INTERNAL GVariant *
lf_save_section_get_state(LfSaveSection *self);

/*
 * lf_save_section_parse:
 * Reads the section's state from @context, which must already be inside
 * the section (lrg_save_context_enter_section()).  The state replaces
 * the kept one only on success; LF_ERROR_INVALID_DATA names the section
 * and what is wrong.
 */
G_GNUC_INTERNAL gboolean
lf_save_section_parse(
	LfSaveSection   *self,
	LrgSaveContext  *context,
	GError         **error
);

G_END_DECLS

#endif /* LF_SAVE_SECTION_PRIVATE_H */
