/*
 * lf-estate-private.h - what the estate, businesses and investments share
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.5.  Not installed and not introspected.  The functions are
 * exported (not G_GNUC_INTERNAL) so the hermetic tests can reach them.
 */

#ifndef LF_ESTATE_PRIVATE_H
#define LF_ESTATE_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* data/tables/estate.yaml */
#define LF_ESTATE_TABLE "estate"

/* element @index of the table's list @path, @fallback when missing */
gint
lf_estate_table_at(
	const gchar *path,
	guint        index,
	gint         fallback
);

/* a name of our own lists, drawn by the keys ("Ilsa Corwen") */
gchar *
lf_estate_make_name(
	guint64 seed,
	guint64 a,
	guint64 b,
	guint64 c
);

/* --- money --- */

/* the gold the purse and the region's account hold together (0 without
 * a session) */
gint64
lf_estate_funds(
	LfEstate *self,
	gint      region
);

/* the gold in the region's account (0 without a bank) */
gint64
lf_estate_account_balance(
	LfEstate *self,
	gint      region
);

/* pays @amount: the purse (when @use_purse), then the region's account;
 * FALSE with LF_ERROR_NOT_ALLOWED and nothing paid when short */
gboolean
lf_estate_pay(
	LfEstate  *self,
	gint       region,
	gint       amount,
	gboolean   use_purse,
	GError   **error
);

/* pays @amount into the region's account; FALSE without a bank */
gboolean
lf_estate_deposit(
	LfEstate *self,
	gint      region,
	gint      amount
);

/* books an entry at the estate's clock */
void
lf_estate_book(
	LfEstate         *self,
	LfLedgerAccount   account,
	guint             source,
	const gchar      *what,
	gint              amount
);

/* emits @point (a broadcast) with "event", "id", "amount", "region" and
 * "text" when the estate has a hook bus */
void
lf_estate_emit(
	LfEstate     *self,
	LfHookPoint   point,
	const gchar  *event,
	guint         id,
	gint          amount,
	gint          region,
	const gchar  *text
);

/* runs a transform hook on "value"; @value without handlers */
gint
lf_estate_transform(
	LfEstate     *self,
	LfHookPoint   point,
	LfHookEvent  *event,
	gint          value
);

/* posts a player-facing message to the session's HUD */
void
lf_estate_message(
	LfEstate    *self,
	const gchar *text
);

/* a boolean option, @fallback without a session */
gboolean
lf_estate_option(
	LfEstate    *self,
	const gchar *name,
	gboolean     fallback
);

/* the region's index this month (the estate's clock) */
gint
lf_estate_index_now(
	LfEstate *self,
	gint      region
);

/* the property @id's state changes for its business (0: vacant again) */
void
lf_estate_set_business(
	LfEstate *self,
	guint     property,
	guint     business
);

/* emits LfEstate::changed */
void
lf_estate_changed(LfEstate *self);

/* --- the parts --- */

LfBusinesses *
lf_businesses_new(LfEstate *estate);

LfInvestments *
lf_investments_new(LfEstate *estate);

/* the region the player stands in, -1 in the wilderness or detached */
gint
lf_estate_player_region(LfEstate *self);

/* --- the gaps unit (G2): staff as people (lf-staff-npcs.c) --- */

/* load ids of offline staff people: the flag, the property (bits 8 ..
 * 31) and the hire's id (bits 0 .. 7) */
#define LF_STAFF_NPC_LOAD_ID_FLAG (G_GUINT64_CONSTANT(0x5354410000000000))

/* a hire's look on the wire and in the world: its role, gender, race,
 * outfit and face, stable for a name */
guint32
lf_staff_npc_pack_look(
	LfStaffRole  role,
	const gchar *name,
	gboolean     redguard
);

/* the role a look carries (a clerk for a bad value) */
LfStaffRole
lf_staff_npc_look_role(guint32 look);

/* the static person of a hire: a townsperson's billboard (the watch's
 * for a guard), the name, a talk service, at @position (nullable) */
LfNpc *
lf_staff_npc_new(
	guint64       load_id,
	const gchar  *name,
	guint32       look,
	const gfloat *position
);

/* the @index-th spot round @anchor where a hire stands: a floor within
 * half a metre of the anchor's with a clear line to it (@collision
 * nullable: the plain ring spot); FALSE when none was found */
gboolean
lf_staff_npc_spot(
	LfCollisionWorld *collision,
	const gfloat     *anchor,
	guint             index,
	gfloat           *out
);

G_END_DECLS

#endif /* LF_ESTATE_PRIVATE_H */
