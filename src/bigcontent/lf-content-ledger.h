/*
 * lf-content-ledger.h - what a character has earned of the big content:
 *                       sigils, Firmament stars, lockouts, clears
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4 (docs/bigcontent/sigils.org, firmament.org).  One
 * record of a character's standing in the big content, the same
 * offline (a section of the save game, "bigcontent") and online (a
 * section of the realm character on the server): the sigils owned and
 * the up to %LF_SIGIL_SLOTS attuned ones whose set bonuses count, the
 * Firmament points earned and the stars unlocked with them, the
 * lockouts of the super dungeons and the Elite Gates, and the clears
 * counted.  It knows the catalogue (#LfContentCatalogue) but nothing of
 * sessions or servers: the effects it totals (lf_content_ledger_get_effect())
 * are applied by #LfBigContent through the formula hooks.
 *
 * The state is an a{sv}: "sigils" a{su} (id, count), "attuned" as,
 * "earned" u (Firmament points), "nodes" as, "lockouts" a{st} (key,
 * seconds it ends at), "clears" a{su} (key, count).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CONTENT_LEDGER_H
#define LF_CONTENT_LEDGER_H

#include <glib-object.h>

#include "lf-types.h"
#include "bigcontent/lf-content-defs.h"

G_BEGIN_DECLS

/**
 * LF_SIGIL_SLOTS:
 *
 * The most sigils attuned at once.
 */
#define LF_SIGIL_SLOTS (6)

/**
 * LF_CONTENT_RESPEC_GOLD:
 *
 * Gold per Firmament point spent that lf_content_ledger_respec() asks
 * for when the caller charges it (the game's option, the realm's key).
 */
#define LF_CONTENT_RESPEC_GOLD (200)

#define LF_TYPE_CONTENT_LEDGER (lf_content_ledger_get_type())
G_DECLARE_FINAL_TYPE(LfContentLedger, lf_content_ledger, LF, CONTENT_LEDGER, GObject)

/**
 * LfContentLedger::changed:
 * @self: the ledger
 *
 * Anything in the ledger changed (a sigil gained or attuned, points
 * earned or spent, a lockout set); the effects may have changed.
 */

/**
 * lf_content_ledger_new:
 * @catalogue: the catalogue the ids refer to (referenced)
 *
 * Returns: (transfer full): an empty ledger
 */
LfContentLedger *
lf_content_ledger_new(LfContentCatalogue *catalogue);

/**
 * lf_content_ledger_get_catalogue:
 * @self: a ledger
 *
 * Returns: (transfer none): its catalogue
 */
LfContentCatalogue *
lf_content_ledger_get_catalogue(LfContentLedger *self);

/**
 * lf_content_ledger_set_catalogue:
 * @self: a ledger
 * @catalogue: the catalogue the ids refer to from now on (referenced)
 *
 * Swaps the catalogue (a mod's overlay came or went) and keeps every
 * id: ids the new catalogue does not know stay on record without
 * effect, as ids of a removed mod always do.  Emits
 * #LfContentLedger::changed when the catalogue differs.
 */
void
lf_content_ledger_set_catalogue(
	LfContentLedger    *self,
	LfContentCatalogue *catalogue
);

/**
 * lf_content_ledger_reset:
 * @self: a ledger
 *
 * Forgets everything (a new game).
 */
void
lf_content_ledger_reset(LfContentLedger *self);

/* --- sigils --- */

/**
 * lf_content_ledger_add_sigil:
 * @self: a ledger
 * @piece_id: a sigil's id
 * @count: how many (1 .. 1000)
 * @error: return location for a #GError
 *
 * Returns: %TRUE; %LF_ERROR_NOT_FOUND for a sigil the catalogue does not
 *   have, %LF_ERROR_INVALID_DATA for a bad count
 */
gboolean
lf_content_ledger_add_sigil(
	LfContentLedger  *self,
	const gchar      *piece_id,
	guint             count,
	GError          **error
);

/**
 * lf_content_ledger_get_sigil_count:
 * @self: a ledger
 * @piece_id: a sigil's id
 *
 * Returns: how many of it the character owns
 */
guint
lf_content_ledger_get_sigil_count(
	LfContentLedger *self,
	const gchar     *piece_id
);

/**
 * lf_content_ledger_attune:
 * @self: a ledger
 * @piece_id: a sigil's id
 * @error: return location for a #GError
 *
 * Attunes an owned sigil: it takes its slot (a sigil already attuned in
 * the same slot gives way), and its set's bonuses count it.
 *
 * Returns: %TRUE; %LF_ERROR_NOT_FOUND for an unknown sigil,
 *   %LF_ERROR_NOT_ALLOWED when it is not owned, already attuned, or
 *   %LF_SIGIL_SLOTS other slots are in use
 */
gboolean
lf_content_ledger_attune(
	LfContentLedger  *self,
	const gchar      *piece_id,
	GError          **error
);

/**
 * lf_content_ledger_unattune:
 * @self: a ledger
 * @piece_id: a sigil's id
 *
 * Returns: %TRUE when it was attuned
 */
gboolean
lf_content_ledger_unattune(
	LfContentLedger *self,
	const gchar     *piece_id
);

/**
 * lf_content_ledger_is_attuned:
 * @self: a ledger
 * @piece_id: a sigil's id
 *
 * Returns: whether it is attuned
 */
gboolean
lf_content_ledger_is_attuned(
	LfContentLedger *self,
	const gchar     *piece_id
);

/**
 * lf_content_ledger_list_attuned:
 * @self: a ledger
 *
 * Returns: (transfer full) (element-type utf8): the attuned sigils'
 *   ids, in the order they were attuned
 */
GPtrArray *
lf_content_ledger_list_attuned(LfContentLedger *self);

/**
 * lf_content_ledger_list_sigils:
 * @self: a ledger
 *
 * Returns: (transfer full) (element-type utf8): the ids of every sigil
 *   owned, sorted
 */
GPtrArray *
lf_content_ledger_list_sigils(LfContentLedger *self);

/**
 * lf_content_ledger_get_set_pieces:
 * @self: a ledger
 * @set_id: a sigil set's id
 *
 * Returns: how many attuned sigils belong to the set
 */
guint
lf_content_ledger_get_set_pieces(
	LfContentLedger *self,
	const gchar     *set_id
);

/**
 * lf_content_ledger_roll_sigil:
 * @self: a ledger
 * @set_id: a sigil set's id
 * @seed: the roll's seed
 *
 * Rolls which sigil of a set a drop is: a piece the character owns
 * fewest of (ties by the seed), so sets fill up before they repeat.
 *
 * Returns: (transfer none) (nullable): the piece's id (owned by the
 *   catalogue), %NULL for an unknown set
 */
const gchar *
lf_content_ledger_roll_sigil(
	LfContentLedger *self,
	const gchar     *set_id,
	guint64          seed
);

/* --- the Firmament --- */

/**
 * lf_content_ledger_add_points:
 * @self: a ledger
 * @points: Firmament points earned (at most 10000 in all)
 */
void
lf_content_ledger_add_points(
	LfContentLedger *self,
	guint            points
);

/**
 * lf_content_ledger_get_points_earned:
 * @self: a ledger
 *
 * Returns: every Firmament point the character earned
 */
guint
lf_content_ledger_get_points_earned(LfContentLedger *self);

/**
 * lf_content_ledger_get_points_spent:
 * @self: a ledger
 *
 * Returns: the points the unlocked stars cost
 */
guint
lf_content_ledger_get_points_spent(LfContentLedger *self);

/**
 * lf_content_ledger_get_points_free:
 * @self: a ledger
 *
 * Returns: the points left to spend
 */
guint
lf_content_ledger_get_points_free(LfContentLedger *self);

/**
 * lf_content_ledger_unlock_node:
 * @self: a ledger
 * @node_id: a star's id
 * @error: return location for a #GError
 *
 * Returns: %TRUE; %LF_ERROR_NOT_FOUND for an unknown star,
 *   %LF_ERROR_NOT_ALLOWED when it is unlocked already, a star it
 *   requires is not, or the free points do not cover its cost
 */
gboolean
lf_content_ledger_unlock_node(
	LfContentLedger  *self,
	const gchar      *node_id,
	GError          **error
);

/**
 * lf_content_ledger_refund_node:
 * @self: a ledger
 * @node_id: a star's id
 * @error: return location for a #GError
 *
 * Takes one unlocked star back, returning its points, when no unlocked
 * star requires it.
 *
 * Returns: %TRUE; %LF_ERROR_NOT_FOUND for an unknown star,
 *   %LF_ERROR_NOT_ALLOWED when it is not unlocked or another star
 *   still needs it
 */
gboolean
lf_content_ledger_refund_node(
	LfContentLedger  *self,
	const gchar      *node_id,
	GError          **error
);

/**
 * lf_content_ledger_respec:
 * @self: a ledger
 *
 * Takes every unlocked star back.
 *
 * Returns: the points returned
 */
guint
lf_content_ledger_respec(LfContentLedger *self);

/**
 * lf_content_ledger_is_node_unlocked:
 * @self: a ledger
 * @node_id: a star's id
 *
 * Returns: whether it is unlocked
 */
gboolean
lf_content_ledger_is_node_unlocked(
	LfContentLedger *self,
	const gchar     *node_id
);

/**
 * lf_content_ledger_list_nodes:
 * @self: a ledger
 *
 * Returns: (transfer full) (element-type utf8): the unlocked stars'
 *   ids, in the order they were unlocked
 */
GPtrArray *
lf_content_ledger_list_nodes(LfContentLedger *self);

/* --- the effects --- */

/**
 * lf_content_ledger_get_effect:
 * @self: a ledger
 * @kind: an effect kind
 *
 * Returns: the sum of the kind's amounts over the bonuses of the sets
 *   with enough attuned pieces and the unlocked stars
 */
gint
lf_content_ledger_get_effect(
	LfContentLedger     *self,
	LfContentEffectKind  kind
);

/**
 * lf_content_ledger_has_effects:
 * @self: a ledger
 *
 * Returns: whether any effect kind is non-zero
 */
gboolean
lf_content_ledger_has_effects(LfContentLedger *self);

/* --- lockouts and clears --- */

/**
 * lf_content_ledger_set_lockout:
 * @self: a ledger
 * @key: what is locked ("super:<id>")
 * @until: the time it ends at (game seconds offline, Unix seconds online)
 */
void
lf_content_ledger_set_lockout(
	LfContentLedger *self,
	const gchar     *key,
	guint64          until
);

/**
 * lf_content_ledger_get_lockout:
 * @self: a ledger
 * @key: what is locked
 *
 * Returns: the time the lockout ends at, 0 when there is none
 */
guint64
lf_content_ledger_get_lockout(
	LfContentLedger *self,
	const gchar     *key
);

/**
 * lf_content_ledger_is_locked:
 * @self: a ledger
 * @key: what is locked
 * @now: the time now (the lockout's clock)
 *
 * Returns: whether @key is locked at @now
 */
gboolean
lf_content_ledger_is_locked(
	LfContentLedger *self,
	const gchar     *key,
	guint64          now
);

/**
 * lf_content_ledger_prune_lockouts:
 * @self: a ledger
 * @now: the time now
 *
 * Returns: how many ended lockouts were forgotten
 */
guint
lf_content_ledger_prune_lockouts(
	LfContentLedger *self,
	guint64          now
);

/**
 * lf_content_ledger_add_clear:
 * @self: a ledger
 * @key: what was cleared ("super:<id>", "elite:<id>", "serpent:<id>",
 *   "shared")
 */
void
lf_content_ledger_add_clear(
	LfContentLedger *self,
	const gchar     *key
);

/**
 * lf_content_ledger_get_clears:
 * @self: a ledger
 * @key: what was cleared
 *
 * Returns: how many times
 */
guint
lf_content_ledger_get_clears(
	LfContentLedger *self,
	const gchar     *key
);

/* --- persistence --- */

/**
 * lf_content_ledger_save_state:
 * @self: a ledger
 *
 * Returns: (transfer full): the state, an a{sv} (see the file's comment)
 */
GVariant *
lf_content_ledger_save_state(LfContentLedger *self);

/**
 * lf_content_ledger_restore_state:
 * @self: a ledger
 * @state: a state
 * @error: return location for a #GError
 *
 * Stages and checks the state, then replaces the ledger with it: the
 * wrong type, a count out of range, more attuned sigils than slots, an
 * attuned sigil that is not owned, two attuned sigils in one slot, a
 * star unlocked without its requirements or points spent past the
 * points earned all refuse the whole state with %LF_ERROR_INVALID_DATA
 * and change nothing.  Ids the catalogue does not know (a mod's, since
 * removed) are kept and count for nothing.
 *
 * Returns: %TRUE when the state was taken
 */
gboolean
lf_content_ledger_restore_state(
	LfContentLedger  *self,
	GVariant         *state,
	GError          **error
);

G_END_DECLS

#endif /* LF_CONTENT_LEDGER_H */
