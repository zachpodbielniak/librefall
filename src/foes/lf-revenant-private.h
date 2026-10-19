/*
 * lf-revenant-private.h - the fields of an LfRevenant, for LfRevenants
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 unit U12.3.  Neither installed nor scanned: only the ledger
 * (lf-revenants.c) and the record (lf-revenant.c) change a revenant.
 */

#ifndef LF_REVENANT_PRIVATE_H
#define LF_REVENANT_PRIVATE_H

#include "foes/lf-revenant.h"

G_BEGIN_DECLS

struct _LfRevenant {
	gint             ref_count;

	guint            id;
	guint            revision;
	guint32          seed;
	gchar           *given;
	gchar           *name;
	gchar           *kind_name;
	gint             mobile_id;
	gboolean         humanoid;
	gint             level;
	gint             grade;
	LfFoeRank        rank;
	guint            affixes;
	LfRevenantDeed   deed;
	LfRevenantState  state;
	LfRevenantEnd    end;
	guint            kills;
	guint            escapes;
	guint            returns;
	guint64          born;
	guint64          due;
	gboolean         has_origin;
	gint             origin_x;
	gint             origin_y;
	gchar           *lair_name;      /* nullable: no lair */
	gint             lair_x;
	gint             lair_y;
	gchar           *trophy;         /* nullable */
	guint64          load_id;        /* the foe it stands as, 0 none */
	gchar           *space_key;      /* nullable: where that foe stands */
	guint            told;           /* spared: whose lair it told of (not saved) */
	LfRevenantHabit  habit;          /* G9: learned of the player ("habit") */
	gboolean         weakness_known; /* G9: its weakness found ("weakness-known") */
};

/*
 * lf_revenant_new_blank:
 * A record with every field at its default (grade 1, biding).
 */
G_GNUC_INTERNAL LfRevenant *
lf_revenant_new_blank(void);

/*
 * lf_revenant_copy:
 * A deep copy (the ledger hands copies to the file).
 */
G_GNUC_INTERNAL LfRevenant *
lf_revenant_copy(const LfRevenant *self);

/*
 * lf_revenant_rename:
 * Its name from its given name and a new epithet for its deed and grade.
 */
G_GNUC_INTERNAL void
lf_revenant_rename(
	LfRevenant  *self,
	const gchar *player
);

/*
 * lf_revenants_arc_attach:
 * G9 (the feud's later arc, lf-revenant-arc.c): connects the arc's
 * hooks (habits learned, the weakness, the last stand, the signature
 * blow) for @self on @hooks; disconnected when @self goes.
 */
G_GNUC_INTERNAL void
lf_revenants_arc_attach(
	LfRevenants *self,
	LfHookBus   *hooks
);

/*
 * lf_revenants_arc_tick:
 * The arc's clock runs on by @delta seconds of play (the ledger's tick).
 */
G_GNUC_INTERNAL void
lf_revenants_arc_tick(
	LfRevenants *self,
	gdouble      delta
);

/*
 * lf_revenants_arc_learn:
 * At a deed: @revenant learns its habit from the player's blows on
 * @enemy (nullable: nothing to learn from).
 */
G_GNUC_INTERNAL void
lf_revenants_arc_learn(
	LfRevenant *revenant,
	LfEnemy    *enemy
);

/*
 * lf_revenants_touch:
 * A record changed: a new revision, the ledger file written, "changed".
 */
G_GNUC_INTERNAL void
lf_revenants_touch(
	LfRevenants *self,
	LfRevenant  *revenant
);

G_END_DECLS

#endif /* LF_REVENANT_PRIVATE_H */
