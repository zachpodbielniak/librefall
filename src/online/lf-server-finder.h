/*
 * lf-server-finder.h - the realm server's group finder
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.1.  Role queues for dungeons, delves and raids on
 * libregnum's LrgMmoMatchmaker, proposals every member answers, groups
 * formed on the server's groups (U16.3), instances (a room per group) on
 * LrgMmoInstances with server bots (U17.3) in the empty seats, and the
 * instance's shared quest.  See docs/online/finder.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_FINDER_H
#define LF_SERVER_FINDER_H

#include <glib-object.h>
#include "lf-types.h"
#include "online/lf-online-finder.h"

G_BEGIN_DECLS

#define LF_TYPE_SERVER_FINDER (lf_server_finder_get_type())

G_DECLARE_FINAL_TYPE(LfServerFinder, lf_server_finder, LF, SERVER_FINDER, GObject)

/**
 * lf_server_get_finder:
 * @self: an #LfServer
 *
 * The realm's group finder.  Signals: #LfServerFinder::formed (instance
 * id, room key), #LfServerFinder::completed (instance id, room key),
 * #LfServerFinder::closed (instance id, room key).
 *
 * Returns: (transfer none): the finder (the server owns it)
 */
LfServerFinder *
lf_server_get_finder(LfServer *self);

/**
 * lf_server_finder_queue:
 * @self: an #LfServerFinder
 * @account: a playing account (a group's leader queues the group)
 * @kind: the activity
 * @map_x: the dungeon's map pixel
 * @map_y: the dungeon's map pixel
 * @tier: the delve tier (1 .. %LF_FINDER_DELVE_TIERS), 0 otherwise
 * @roles: the roles @account offers (a mask of #LfBotRole bits)
 * @name: (nullable): the activity's name (the first ticket names it)
 * @error: return location for a #GError
 *
 * What a client's queue request does: checks and queues @account, or
 * its whole group, for the activity.  A party member's roles are the
 * ones each set with roles (all by default).
 *
 * Returns: whether queued; %LF_ERROR_NOT_ALLOWED with the reason
 *   otherwise (already queued, in an instance, not the leader, a party
 *   that cannot be seated, an unknown raid, ...)
 */
gboolean
lf_server_finder_queue(
	LfServerFinder  *self,
	const gchar     *account,
	LfFinderKind     kind,
	gint             map_x,
	gint             map_y,
	guint            tier,
	guint            roles,
	const gchar     *name,
	GError         **error
);

/**
 * lf_server_finder_leave:
 * @self: an #LfServerFinder
 * @account: a queued account
 *
 * Takes @account's ticket (its whole party) out of the queue.
 *
 * Returns: whether it was queued
 */
gboolean
lf_server_finder_leave(
	LfServerFinder *self,
	const gchar    *account
);

/**
 * lf_server_finder_answer:
 * @self: an #LfServerFinder
 * @account: a member of a proposal
 * @accept: whether @account accepts the group
 *
 * Answers a proposal.  When everyone accepted, the group forms; a
 * decline sends the others back to the queue at their place and takes
 * the decliner's ticket out.
 *
 * Returns: whether @account had a proposal to answer
 */
gboolean
lf_server_finder_answer(
	LfServerFinder *self,
	const gchar    *account,
	gboolean        accept
);

/**
 * lf_server_finder_set_roles:
 * @self: an #LfServerFinder
 * @account: a playing account
 * @roles: the role mask
 * @error: return location for a #GError
 *
 * A role swap: the roles @account offers from now on (kept for its next
 * queue; while queued the ticket keeps its place; in an instance the
 * player's role changes).
 *
 * Returns: whether changed; %LF_ERROR_NOT_ALLOWED with the reason
 */
gboolean
lf_server_finder_set_roles(
	LfServerFinder  *self,
	const gchar     *account,
	guint            roles,
	GError         **error
);

/**
 * lf_server_finder_quit:
 * @self: an #LfServerFinder
 * @account: an instance member
 *
 * @account leaves the instance and the finder's group; its seat is free
 * (a bot may take it).
 *
 * Returns: whether @account was a member of an instance
 */
gboolean
lf_server_finder_quit(
	LfServerFinder *self,
	const gchar    *account
);

/**
 * lf_server_finder_get_status:
 * @self: an #LfServerFinder
 * @account: an account
 *
 * Returns: where @account stands
 */
LfFinderStatus
lf_server_finder_get_status(
	LfServerFinder *self,
	const gchar    *account
);

/**
 * lf_server_finder_get_queued:
 * @self: an #LfServerFinder
 *
 * Returns: the accounts waiting in every queue
 */
guint
lf_server_finder_get_queued(LfServerFinder *self);

/**
 * lf_server_finder_get_instance_count:
 * @self: an #LfServerFinder
 *
 * Returns: the open instances
 */
guint
lf_server_finder_get_instance_count(LfServerFinder *self);

/**
 * lf_server_finder_get_instance_room:
 * @self: an #LfServerFinder
 * @account: an account
 *
 * Returns: (transfer none) (nullable): the room key of the instance
 *   @account belongs to
 */
const gchar *
lf_server_finder_get_instance_room(
	LfServerFinder *self,
	const gchar    *account
);

/**
 * lf_server_finder_list_members:
 * @self: an #LfServerFinder
 * @account: an instance member
 *
 * Returns: (transfer full) (nullable): the members of @account's
 *   instance (bots too), %NULL when it has none
 */
GStrv
lf_server_finder_list_members(
	LfServerFinder *self,
	const gchar    *account
);

/**
 * lf_server_finder_get_progress:
 * @self: an #LfServerFinder
 * @account: an instance member
 * @out_objective: (out) (optional): foes to slay (0: no objective)
 * @out_completed: (out) (optional): whether the shared quest is done
 *
 * Returns: foes slain in @account's instance
 */
guint
lf_server_finder_get_progress(
	LfServerFinder *self,
	const gchar    *account,
	guint          *out_objective,
	gboolean       *out_completed
);

/**
 * lf_server_finder_get_completions:
 * @self: an #LfServerFinder
 * @account: an account
 *
 * Returns: the finder activities @account completed
 */
guint
lf_server_finder_get_completions(
	LfServerFinder *self,
	const gchar    *account
);

/**
 * lf_server_finder_advance:
 * @self: an #LfServerFinder
 * @seconds: seconds to move the finder's clock on (tests)
 *
 * Moves the finder's clock (queues, proposals, offline seats, instance
 * expiry) without waiting.
 */
void
lf_server_finder_advance(
	LfServerFinder *self,
	gdouble         seconds
);

/**
 * lf_server_finder_set_session_source:
 * @self: an #LfServerFinder
 * @source: (nullable): the realm's own session source (librefall-server
 *   with its arena2), %NULL for none
 *
 * M19 integration: the session that rolls a finder delve's pieces (the
 * run's rewards of M12's tier table); since the gaps unit (G4) each
 * member gets pieces of their own at the completion
 * (lf_server_finder_get_personal_pieces()) and the keeper's body holds
 * the tier's gold only.  Without a source there are no pieces.
 */
void
lf_server_finder_set_session_source(
	LfServerFinder        *self,
	LfServerSessionSource *source
);

/**
 * lf_server_finder_get_personal_pieces:
 * @self: an #LfServerFinder
 * @account: a member of a finder delve
 *
 * The gaps unit (G4): the pieces @account gets when the delve is done,
 * rolled with a seed of the instance and the member (the same answer
 * every time, another for each member), paid into the member's bag at
 * the completion (by the realm's mail when away, by the guest's session
 * mailbox for a guest away).
 *
 * Returns: (transfer floating) (nullable): an a(syuay) of plan items,
 *   %NULL outside a delve or without a session source
 */
GVariant *
lf_server_finder_get_personal_pieces(
	LfServerFinder *self,
	const gchar    *account
);

G_END_DECLS

#endif /* LF_SERVER_FINDER_H */
