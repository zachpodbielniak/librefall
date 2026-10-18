/*
 * lf-server-accounts.h - accounts, guests and session tokens of a
 * librefall server
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  Accounts are libregnum's LrgMmoAuth: PBKDF2-HMAC-SHA256
 * (600000 iterations, random salt) credentials, one-hour random bearer
 * tokens stored only as hashes, bans that invalidate tokens.  Password
 * work is slow by design, so every request runs on the service's one
 * worker thread (LrgMmoAuth and its store are confined to it) and
 * answers on the caller's main context; the server's tick never waits
 * for a hash.  Guests are accounts without credentials: an id
 * "guest-XXXXXXXX", a display name and a random token that expires
 * after guest-token-seconds, held in memory only.  See
 * docs/online/security.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_ACCOUNTS_H
#define LF_SERVER_ACCOUNTS_H

#include <gio/gio.h>

#include "lf-types.h"
#include "online/lf-online-protocol.h"
#include "online/lf-server-config.h"

G_BEGIN_DECLS

/* ------------------------------------------------------------------ */
/* LfServerIdentity                                                   */

/**
 * LfServerIdentity:
 *
 * Who a login proved to be: a reference-counted, immutable record.
 */
typedef struct _LfServerIdentity LfServerIdentity;

GType lf_server_identity_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SERVER_IDENTITY (lf_server_identity_get_type())

/**
 * lf_server_identity_new:
 * @account: the verified account id
 * @display_name: the name shown to others
 * @token: the session token (a secret: never log it)
 * @expires: the token's expiry, Unix seconds
 * @guest: whether this is a guest
 *
 * Returns: (transfer full): a new identity
 */
LfServerIdentity *
lf_server_identity_new(
	const gchar *account,
	const gchar *display_name,
	const gchar *token,
	gint64       expires,
	gboolean     guest
);

/**
 * lf_server_identity_ref:
 * @self: an #LfServerIdentity
 *
 * Returns: (transfer full): @self
 */
LfServerIdentity *
lf_server_identity_ref(LfServerIdentity *self);

/**
 * lf_server_identity_unref:
 * @self: (transfer full): an #LfServerIdentity
 *
 * Wipes the token from memory with the last reference.
 */
void
lf_server_identity_unref(LfServerIdentity *self);

/**
 * lf_server_identity_get_account:
 * @self: an #LfServerIdentity
 *
 * Returns: (transfer none): the account id
 */
const gchar *
lf_server_identity_get_account(LfServerIdentity *self);

/**
 * lf_server_identity_get_display_name:
 * @self: an #LfServerIdentity
 *
 * Returns: (transfer none): the display name
 */
const gchar *
lf_server_identity_get_display_name(LfServerIdentity *self);

/**
 * lf_server_identity_get_token:
 * @self: an #LfServerIdentity
 *
 * Returns: (transfer none): the session token
 */
const gchar *
lf_server_identity_get_token(LfServerIdentity *self);

/**
 * lf_server_identity_get_expires:
 * @self: an #LfServerIdentity
 *
 * Returns: the token's expiry, Unix seconds
 */
gint64
lf_server_identity_get_expires(LfServerIdentity *self);

/**
 * lf_server_identity_is_guest:
 * @self: an #LfServerIdentity
 *
 * Returns: whether this is a guest
 */
gboolean
lf_server_identity_is_guest(LfServerIdentity *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfServerIdentity, lf_server_identity_unref)

/* ------------------------------------------------------------------ */
/* LfServerAccounts                                                   */

#define LF_TYPE_SERVER_ACCOUNTS (lf_server_accounts_get_type())
G_DECLARE_FINAL_TYPE(LfServerAccounts, lf_server_accounts, LF, SERVER_ACCOUNTS, GObject)

/**
 * lf_server_accounts_new:
 * @config: the server configuration (registration, guests, guest tokens)
 * @store_location: the store the worker opens for credentials (as
 *   lf_server_store_new())
 * @error: return location for a #GError
 *
 * Starts the worker thread and opens the credential store on it.
 *
 * Returns: (transfer full) (nullable): the service
 */
LfServerAccounts *
lf_server_accounts_new(
	LfServerConfig  *config,
	const gchar     *store_location,
	GError         **error
);

/**
 * lf_server_accounts_authenticate_async:
 * @self: an #LfServerAccounts
 * @mode: how to authenticate
 * @account: the account id ("" for a guest)
 * @secret: the password (login, register) or token (resume); "" for a
 *   new guest
 * @display_name: the wanted display name ("" for the account id, or a
 *   generated guest name)
 * @cancellable: (nullable): a #GCancellable
 * @callback: called on the caller's thread-default main context
 * @user_data: data for @callback
 *
 * Queues the request on the worker.  A refused request finishes with an
 * #LF_ONLINE_ERROR whose code is the #LfOnlineRefusal.
 */
void
lf_server_accounts_authenticate_async(
	LfServerAccounts    *self,
	LfOnlineMode         mode,
	const gchar         *account,
	const gchar         *secret,
	const gchar         *display_name,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
);

/**
 * lf_server_accounts_authenticate_finish:
 * @self: an #LfServerAccounts
 * @result: the #GAsyncResult
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the identity
 */
LfServerIdentity *
lf_server_accounts_authenticate_finish(
	LfServerAccounts  *self,
	GAsyncResult      *result,
	GError           **error
);

/**
 * lf_server_accounts_authenticate:
 * @self: an #LfServerAccounts
 * @mode: how to authenticate
 * @account: the account id
 * @secret: the password or token
 * @display_name: the wanted display name
 * @error: return location for a #GError
 *
 * The blocking form for administration and tests: runs the request on
 * the worker and waits for it.  Never call it from a server's tick.
 *
 * Returns: (transfer full) (nullable): the identity
 */
LfServerIdentity *
lf_server_accounts_authenticate(
	LfServerAccounts  *self,
	LfOnlineMode       mode,
	const gchar       *account,
	const gchar       *secret,
	const gchar       *display_name,
	GError           **error
);

/**
 * lf_server_accounts_create:
 * @self: an #LfServerAccounts
 * @account: a valid account id
 * @password: 12 to 1024 bytes
 * @error: return location for a #GError
 *
 * Creates an account even when registration is closed (the
 * administrator's `librefall-server --create-account`).  Blocking.
 *
 * Returns: %TRUE when created
 */
gboolean
lf_server_accounts_create(
	LfServerAccounts  *self,
	const gchar       *account,
	const gchar       *password,
	GError           **error
);

/**
 * lf_server_accounts_set_banned:
 * @self: an #LfServerAccounts
 * @account: an account id
 * @banned: the new state
 * @error: return location for a #GError
 *
 * Bans or unbans; a ban invalidates every token of the account.
 * Blocking.
 *
 * Returns: %TRUE when changed
 */
gboolean
lf_server_accounts_set_banned(
	LfServerAccounts  *self,
	const gchar       *account,
	gboolean           banned,
	GError           **error
);

/**
 * lf_server_accounts_revoke:
 * @self: an #LfServerAccounts
 * @token: a session token
 *
 * Revokes a token (an orderly logout) in the background.
 */
void
lf_server_accounts_revoke(
	LfServerAccounts *self,
	const gchar      *token
);

/**
 * lf_server_accounts_get_guest_count:
 * @self: an #LfServerAccounts
 *
 * Returns: how many guest tokens are still valid
 */
guint
lf_server_accounts_get_guest_count(LfServerAccounts *self);

/**
 * lf_server_accounts_set_clock_offset:
 * @self: an #LfServerAccounts
 * @seconds: added to the Unix time the service uses
 *
 * Moves the service's clock (tests: token expiry without waiting).
 */
void
lf_server_accounts_set_clock_offset(
	LfServerAccounts *self,
	gint64            seconds
);

G_END_DECLS

#endif /* LF_SERVER_ACCOUNTS_H */
