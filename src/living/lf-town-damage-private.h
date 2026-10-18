/*
 * lf-town-damage-private.h - the raids' damage to towns: the wrecked
 * buildings and the townspeople lost, kept per town
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 gaps (U13.11).  Not installed, not scanned.  The book is a plain
 * table owned by LfLiving (lf-living.c); it knows nothing of the world:
 * the living world chooses the buildings, the book remembers them, ages
 * the repairs and saves.  See docs/living/roads.org.
 */

#ifndef LF_TOWN_DAMAGE_PRIVATE_H
#define LF_TOWN_DAMAGE_PRIVATE_H

#include <glib.h>

G_BEGIN_DECLS

/* the saved shape of one town's record: name, wrecked building keys, casualties, next repair (world seconds) */
#define LF_TOWN_DAMAGE_TYPE "(saiut)"

typedef struct _LfTownDamageBook LfTownDamageBook;

G_GNUC_INTERNAL LfTownDamageBook *
lf_town_damage_book_new(void);

G_GNUC_INTERNAL void
lf_town_damage_book_free(LfTownDamageBook *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfTownDamageBook, lf_town_damage_book_free)

G_GNUC_INTERNAL void
lf_town_damage_book_clear(LfTownDamageBook *self);

/* wrecks @n more buildings (@keys, ones already wrecked are skipped) and
 * adds @casualties; the first repair is due at @due.  Returns the buildings newly wrecked. */
G_GNUC_INTERNAL guint
lf_town_damage_book_add(
	LfTownDamageBook *self,
	const gchar      *town,
	const gint       *keys,
	guint             n,
	guint             casualties,
	guint64           due
);

G_GNUC_INTERNAL gboolean
lf_town_damage_book_is_wrecked(
	LfTownDamageBook *self,
	const gchar      *town,
	gint              key
);

G_GNUC_INTERNAL guint
lf_town_damage_book_get_wrecked_count(
	LfTownDamageBook *self,
	const gchar      *town
);

/* the wrecked keys of a town, oldest first (a new array, free it); NULL for none */
G_GNUC_INTERNAL GArray *
lf_town_damage_book_get_wrecked(
	LfTownDamageBook *self,
	const gchar      *town
);

G_GNUC_INTERNAL guint
lf_town_damage_book_get_casualties(
	LfTownDamageBook *self,
	const gchar      *town
);

/* repairs one building (and lets one of the lost return when none is
 * wrecked any more); TRUE when it was wrecked */
G_GNUC_INTERNAL gboolean
lf_town_damage_book_repair(
	LfTownDamageBook *self,
	const gchar      *town,
	gint              key
);

/* the town's own recovery up to @clock: one building a @period seconds, oldest first, and
 * a casualty's place filled with each; returns the buildings repaired (all towns) */
G_GNUC_INTERNAL guint
lf_town_damage_book_advance(
	LfTownDamageBook *self,
	guint64           clock,
	guint64           period
);

G_GNUC_INTERNAL guint
lf_town_damage_book_get_town_count(LfTownDamageBook *self);

G_GNUC_INTERNAL GVariant *
lf_town_damage_book_save(LfTownDamageBook *self);

/* replaces the book from "a(saiut)"; nothing changes with an error */
G_GNUC_INTERNAL gboolean
lf_town_damage_book_restore(
	LfTownDamageBook  *self,
	GVariant          *state,
	GError           **error
);

G_END_DECLS

#endif /* LF_TOWN_DAMAGE_PRIVATE_H */
