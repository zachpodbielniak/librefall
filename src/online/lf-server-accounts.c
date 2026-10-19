/*
 * lf-server-accounts.c - accounts, guests and session tokens of a
 * librefall server
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  One worker thread owns the LrgMmoStore and
 * LrgMmoAuth (both are confined to the thread that uses them); requests
 * travel to it on an asynchronous queue and come back as GTask results
 * on the requester's main context, or through a condition variable for
 * the blocking administration calls.
 */

#include "librefall.h"

#include <errno.h>
#include <string.h>
#include <sys/random.h>
#include <libregnum.h>

#define GUEST_PREFIX "guest-"
#define GUEST_TOKEN_PREFIX "g."
#define ACCOUNT_TOKEN_SECONDS (3600)

/* ------------------------------------------------------------------ */
/* LfServerIdentity                                                   */

struct _LfServerIdentity {
	gint     ref_count;
	gchar   *account;
	gchar   *display_name;
	gchar   *token;
	gint64   expires;
	gboolean guest;
};

G_DEFINE_BOXED_TYPE(LfServerIdentity, lf_server_identity,
                    lf_server_identity_ref, lf_server_identity_unref)

LfServerIdentity *
lf_server_identity_new(
	const gchar *account,
	const gchar *display_name,
	const gchar *token,
	gint64       expires,
	gboolean     guest
){
	LfServerIdentity *self;

	g_return_val_if_fail(account != NULL, NULL);

	self = g_new0(LfServerIdentity, 1);
	self->ref_count = 1;
	self->account = g_strdup(account);
	self->display_name = g_strdup(display_name != NULL ? display_name : account);
	self->token = g_strdup(token != NULL ? token : "");
	self->expires = expires;
	self->guest = guest;
	return self;
}

LfServerIdentity *
lf_server_identity_ref(LfServerIdentity *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_server_identity_unref(LfServerIdentity *self)
{
	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	/* the token is a bearer secret: wipe it */
	if (self->token != NULL)
		memset(self->token, 0, strlen(self->token));
	g_free(self->token);
	g_free(self->account);
	g_free(self->display_name);
	g_free(self);
}

const gchar *
lf_server_identity_get_account(LfServerIdentity *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->account;
}

const gchar *
lf_server_identity_get_display_name(LfServerIdentity *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->display_name;
}

const gchar *
lf_server_identity_get_token(LfServerIdentity *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->token;
}

gint64
lf_server_identity_get_expires(LfServerIdentity *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->expires;
}

gboolean
lf_server_identity_is_guest(LfServerIdentity *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->guest;
}

/* ------------------------------------------------------------------ */
/* Jobs                                                               */

typedef enum {
	JOB_AUTHENTICATE,
	JOB_CREATE,
	JOB_BAN,
	JOB_REVOKE,
	JOB_QUIT
} JobKind;

typedef struct {
	JobKind       kind;
	LfOnlineMode  mode;
	gchar        *account;
	gchar        *secret;
	gchar        *display_name;
	gboolean      banned;

	/* asynchronous requests answer through the task ... */
	GTask        *task;

	/* ... blocking ones through these */
	GMutex        lock;
	GCond         cond;
	gboolean      done;
	gboolean      ok;
	LfServerIdentity *identity;
	GError       *error;
} Job;

static void
wipe_free(gchar *secret)
{
	if (secret != NULL)
		memset(secret, 0, strlen(secret));
	g_free(secret);
}

static void
job_free(Job *job)
{
	wipe_free(job->secret);
	g_free(job->account);
	g_free(job->display_name);
	g_clear_object(&job->task);
	g_clear_pointer(&job->identity, lf_server_identity_unref);
	g_clear_error(&job->error);
	g_mutex_clear(&job->lock);
	g_cond_clear(&job->cond);
	g_free(job);
}

static Job *
job_new(JobKind kind)
{
	Job *job;

	job = g_new0(Job, 1);
	job->kind = kind;
	g_mutex_init(&job->lock);
	g_cond_init(&job->cond);
	return job;
}

typedef struct {
	gchar  *account;
	gchar  *display_name;
	gint64  expires;
} Guest;

static void
guest_free(gpointer data)
{
	Guest *guest;

	guest = (Guest *)data;
	g_free(guest->account);
	g_free(guest->display_name);
	g_free(guest);
}

struct _LfServerAccounts {
	GObject         parent_instance;
	LfServerConfig *config;          /* owned; read on both threads (immutable while running) */
	gchar          *store_location;
	GThread        *worker;
	GAsyncQueue    *jobs;            /* Job* */

	/* the worker's own objects */
	LrgMmoStore    *store;
	LrgMmoAuth     *auth;
	GError         *open_error;      /* set by the worker when the store failed */
	GMutex          open_lock;
	GCond           open_cond;
	gboolean        opened;

	/* guests: token hash -> Guest, shared under the lock */
	GMutex          guest_lock;
	GHashTable     *guests;
	gint64          clock_offset;
	gboolean        boolean_guard;
};

G_DEFINE_FINAL_TYPE(LfServerAccounts, lf_server_accounts, G_TYPE_OBJECT)

static gint64
now_seconds(LfServerAccounts *self)
{
	gint64 offset;

	g_mutex_lock(&self->guest_lock);
	offset = self->clock_offset;
	g_mutex_unlock(&self->guest_lock);
	return g_get_real_time() / G_USEC_PER_SEC + offset;
}

/* random hex from the kernel's CSPRNG */
static gboolean
random_hex(
	gsize    bytes,
	gchar  **out,
	GError **error
){
	guint8 buffer[64];
	GString *text;
	gsize filled;
	gsize i;

	g_return_val_if_fail(bytes <= sizeof(buffer), FALSE);

	filled = 0;
	while (filled < bytes) {
		gssize n;

		n = getrandom(buffer + filled, bytes - filled, 0);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			g_set_error(error, LF_ONLINE_ERROR, LF_ONLINE_REFUSAL_SERVER_ERROR,
			            "no secure random numbers: %s", g_strerror(errno));
			return FALSE;
		}
		filled += (gsize)n;
	}
	text = g_string_sized_new(bytes * 2);
	for (i = 0; i < bytes; i++)
		g_string_append_printf(text, "%02x", buffer[i]);
	memset(buffer, 0, sizeof(buffer));
	*out = g_string_free(text, FALSE);
	return TRUE;
}

static gchar *
token_hash(const gchar *token)
{
	return g_compute_checksum_for_string(G_CHECKSUM_SHA256, token, -1);
}

static gboolean
refuse(
	GError          **error,
	LfOnlineRefusal   reason,
	const gchar      *message
){
	g_set_error_literal(error, LF_ONLINE_ERROR, (gint)reason, message);
	return FALSE;
}

/* the requested display name if valid, else @fallback */
static gchar *
pick_display_name(
	const gchar *wanted,
	const gchar *fallback
){
	if (wanted != NULL && lf_online_display_name_is_valid(wanted))
		return g_strdup(wanted);
	return g_strdup(fallback);
}

/* ------------------------------------------------------------------ */
/* Worker side                                                        */

static LfServerIdentity *
do_guest(
	LfServerAccounts  *self,
	Job               *job,
	GError           **error
){
	g_autofree gchar *id = NULL;
	g_autofree gchar *secret = NULL;
	g_autofree gchar *token = NULL;
	g_autofree gchar *fallback = NULL;
	Guest *guest;
	gint64 now;

	if (!lf_server_config_get_allow_guests(self->config)) {
		refuse(error, LF_ONLINE_REFUSAL_GUESTS_CLOSED, "this server does not take guests");
		return NULL;
	}
	if (!random_hex(4, &id, error) || !random_hex(32, &secret, error))
		return NULL;

	now = now_seconds(self);
	token = g_strconcat(GUEST_TOKEN_PREFIX, secret, NULL);
	memset(secret, 0, strlen(secret));
	guest = g_new0(Guest, 1);
	guest->account = g_strconcat(GUEST_PREFIX, id, NULL);
	fallback = g_strdup_printf("Guest %u", (guint)(g_ascii_strtoull(id, NULL, 16) % 10000));
	guest->display_name = pick_display_name(job->display_name, fallback);
	guest->expires = now + lf_server_config_get_guest_token_seconds(self->config);

	g_mutex_lock(&self->guest_lock);
	g_hash_table_replace(self->guests, token_hash(token), guest);
	g_mutex_unlock(&self->guest_lock);

	return lf_server_identity_new(guest->account, guest->display_name, token,
	                              guest->expires, TRUE);
}

/* resumes a guest by its token, renewing the expiry */
static LfServerIdentity *
resume_guest(
	LfServerAccounts  *self,
	const gchar       *token,
	GError           **error
){
	g_autofree gchar *hash = NULL;
	LfServerIdentity *identity;
	Guest *guest;
	gint64 now;

	now = now_seconds(self);
	hash = token_hash(token);
	identity = NULL;
	g_mutex_lock(&self->guest_lock);
	guest = (Guest *)g_hash_table_lookup(self->guests, hash);
	if (guest != NULL && guest->expires <= now) {
		g_hash_table_remove(self->guests, hash);
		guest = NULL;
	}
	if (guest != NULL) {
		guest->expires = now + lf_server_config_get_guest_token_seconds(self->config);
		identity = lf_server_identity_new(guest->account, guest->display_name, token,
		                                  guest->expires, TRUE);
	}
	g_mutex_unlock(&self->guest_lock);
	if (identity == NULL)
		refuse(error, LF_ONLINE_REFUSAL_TOKEN_EXPIRED,
		       "the guest's token is unknown or expired: join as a new guest");
	return identity;
}

/* maps a libregnum auth error to a refusal */
static void
auth_failed(
	GError          **error,
	GError           *local,
	LfOnlineRefusal   permission_reason,
	const gchar      *permission_message
){
	if (local == NULL) {
		refuse(error, LF_ONLINE_REFUSAL_SERVER_ERROR, "the account service failed");
		return;
	}
	if (local->domain == G_IO_ERROR) {
		switch (local->code) {
		case G_IO_ERROR_PERMISSION_DENIED:
			refuse(error, permission_reason, permission_message);
			return;
		case G_IO_ERROR_WRONG_ETAG:
		case G_IO_ERROR_EXISTS:
			refuse(error, LF_ONLINE_REFUSAL_ACCOUNT_EXISTS, "that account exists already");
			return;
		case G_IO_ERROR_INVALID_ARGUMENT:
			/* libregnum's wording names the rule (password length, id) */
			refuse(error, LF_ONLINE_REFUSAL_BAD_CREDENTIALS, local->message);
			return;
		default:
			break;
		}
	}
	g_warning("online accounts: %s", local->message);
	refuse(error, LF_ONLINE_REFUSAL_SERVER_ERROR, "the account service failed");
}

static LfServerIdentity *
do_authenticate(
	LfServerAccounts  *self,
	Job               *job,
	GError           **error
){
	g_autoptr(GError) local = NULL;
	g_autofree gchar *display = NULL;
	gchar *token;
	gchar *account;
	LfServerIdentity *identity;
	gint64 now;

	now = now_seconds(self);
	switch (job->mode) {
	case LF_ONLINE_MODE_GUEST:
		return do_guest(self, job, error);

	case LF_ONLINE_MODE_RESUME:
		if (job->secret == NULL || job->secret[0] == '\0') {
			refuse(error, LF_ONLINE_REFUSAL_TOKEN_EXPIRED, "no session token");
			return NULL;
		}
		if (g_str_has_prefix(job->secret, GUEST_TOKEN_PREFIX))
			return resume_guest(self, job->secret, error);
		/* an account token: verify, then rotate (the old one dies) */
		account = lrg_mmo_auth_verify(self->auth, job->secret, now, &local);
		if (account == NULL) {
			auth_failed(error, local, LF_ONLINE_REFUSAL_TOKEN_EXPIRED,
			            "the session token is invalid or expired: log in again");
			return NULL;
		}
		token = lrg_mmo_auth_rotate(self->auth, job->secret, now, &local);
		if (token == NULL) {
			g_free(account);
			auth_failed(error, local, LF_ONLINE_REFUSAL_TOKEN_EXPIRED,
			            "the session token is invalid or expired: log in again");
			return NULL;
		}
		display = pick_display_name(job->display_name, account);
		identity = lf_server_identity_new(account, display, token, now + ACCOUNT_TOKEN_SECONDS,
		                                  FALSE);
		wipe_free(token);
		g_free(account);
		return identity;

	case LF_ONLINE_MODE_REGISTER:
		if (!lf_server_config_get_allow_registration(self->config)) {
			refuse(error, LF_ONLINE_REFUSAL_REGISTRATION_CLOSED,
			       "this server does not create accounts: ask its administrator");
			return NULL;
		}
		if (!lf_online_account_is_valid(job->account) ||
		    g_str_has_prefix(job->account, GUEST_PREFIX) ||
		    lf_server_account_is_bot(job->account)) {
			refuse(error, LF_ONLINE_REFUSAL_INVALID_NAME,
			       "account names are 1 to 64 letters, digits, _ or - and not guest-... or bot-...");
			return NULL;
		}
		if (!lrg_mmo_auth_register(self->auth, job->account, job->secret, &local)) {
			auth_failed(error, local, LF_ONLINE_REFUSAL_BAD_CREDENTIALS, "registration refused");
			return NULL;
		}
		g_clear_error(&local);
		G_GNUC_FALLTHROUGH;

	case LF_ONLINE_MODE_LOGIN:
	default:
		if (!lf_online_account_is_valid(job->account) ||
		    g_str_has_prefix(job->account, GUEST_PREFIX) || lf_server_account_is_bot(job->account)) {
			refuse(error, LF_ONLINE_REFUSAL_INVALID_NAME, "not a valid account name");
			return NULL;
		}
		token = lrg_mmo_auth_login(self->auth, job->account, job->secret, now, &local);
		if (token == NULL) {
			/* one answer for unknown, wrong and banned: no account probing */
			auth_failed(error, local, LF_ONLINE_REFUSAL_BAD_CREDENTIALS,
			            "unknown account or wrong password");
			return NULL;
		}
		display = pick_display_name(job->display_name, job->account);
		identity = lf_server_identity_new(job->account, display, token,
		                                  now + ACCOUNT_TOKEN_SECONDS, FALSE);
		wipe_free(token);
		return identity;
	}
}

static void
run_job(
	LfServerAccounts *self,
	Job              *job
){
	g_autoptr(GError) error = NULL;
	LfServerIdentity *identity;
	gboolean ok;

	identity = NULL;
	ok = FALSE;
	if (self->auth == NULL) {
		g_set_error(&error, LF_ONLINE_ERROR, LF_ONLINE_REFUSAL_SERVER_ERROR,
		            "the account store is not open");
	} else {
		switch (job->kind) {
		case JOB_AUTHENTICATE:
			identity = do_authenticate(self, job, &error);
			ok = identity != NULL;
			break;
		case JOB_CREATE:
			if (!lf_online_account_is_valid(job->account) ||
			    g_str_has_prefix(job->account, GUEST_PREFIX) ||
			    lf_server_account_is_bot(job->account)) {
				refuse(&error, LF_ONLINE_REFUSAL_INVALID_NAME, "not a valid account name");
				break;
			}
			ok = lrg_mmo_auth_register(self->auth, job->account, job->secret, &error);
			if (!ok) {
				GError *mapped;

				mapped = NULL;
				auth_failed(&mapped, error, LF_ONLINE_REFUSAL_BAD_CREDENTIALS,
				            "registration refused");
				g_clear_error(&error);
				error = mapped;
			}
			break;
		case JOB_BAN:
			ok = lrg_mmo_auth_set_banned(self->auth, job->account, job->banned, &error);
			break;
		case JOB_REVOKE:
			if (g_str_has_prefix(job->secret, GUEST_TOKEN_PREFIX)) {
				g_autofree gchar *hash = NULL;

				hash = token_hash(job->secret);
				g_mutex_lock(&self->guest_lock);
				g_hash_table_remove(self->guests, hash);
				g_mutex_unlock(&self->guest_lock);
				ok = TRUE;
			} else {
				ok = lrg_mmo_auth_revoke(self->auth, job->secret, &error);
			}
			break;
		case JOB_QUIT:
		default:
			ok = TRUE;
			break;
		}
	}

	if (job->task != NULL) {
		if (identity != NULL)
			g_task_return_pointer(job->task, identity, (GDestroyNotify)lf_server_identity_unref);
		else
			g_task_return_error(job->task, g_steal_pointer(&error));
		job_free(job);
		return;
	}
	if (job->kind == JOB_REVOKE) {
		/* fire and forget */
		if (error != NULL)
			g_debug("online accounts: revoke: %s", error->message);
		g_clear_pointer(&identity, lf_server_identity_unref);
		job_free(job);
		return;
	}

	/* blocking caller: hand the result over and wake it */
	g_mutex_lock(&job->lock);
	job->ok = ok;
	job->identity = identity;
	job->error = g_steal_pointer(&error);
	job->done = TRUE;
	g_cond_signal(&job->cond);
	g_mutex_unlock(&job->lock);
}

static gpointer
worker_main(gpointer data)
{
	LfServerAccounts *self;
	g_autoptr(GError) error = NULL;

	self = (LfServerAccounts *)data;

	/* the store and auth live and die on this thread */
	if (g_str_has_prefix(self->store_location, "postgres:"))
		self->store = lrg_mmo_store_new_postgres(self->store_location + strlen("postgres:"), &error);
	else
		self->store = lrg_mmo_store_new(self->store_location, &error);
	if (self->store != NULL)
		self->auth = lrg_mmo_auth_new(self->store);

	g_mutex_lock(&self->open_lock);
	self->open_error = g_steal_pointer(&error);
	self->opened = TRUE;
	g_cond_signal(&self->open_cond);
	g_mutex_unlock(&self->open_lock);

	for (;;) {
		Job *job;

		job = (Job *)g_async_queue_pop(self->jobs);
		if (job->kind == JOB_QUIT) {
			job_free(job);
			break;
		}
		run_job(self, job);
	}

	g_clear_object(&self->auth);
	g_clear_object(&self->store);
	return NULL;
}

/* ------------------------------------------------------------------ */
/* Caller side                                                        */

static void
lf_server_accounts_dispose(GObject *object)
{
	LfServerAccounts *self;

	self = LF_SERVER_ACCOUNTS(object);
	if (self->worker != NULL) {
		/* the quit job runs after every queued request */
		g_async_queue_push(self->jobs, job_new(JOB_QUIT));
		g_thread_join(self->worker);
		self->worker = NULL;
	}
	G_OBJECT_CLASS(lf_server_accounts_parent_class)->dispose(object);
}

static void
lf_server_accounts_finalize(GObject *object)
{
	LfServerAccounts *self;

	self = LF_SERVER_ACCOUNTS(object);
	g_clear_object(&self->config);
	g_clear_pointer(&self->store_location, g_free);
	g_clear_pointer(&self->jobs, g_async_queue_unref);
	g_clear_pointer(&self->guests, g_hash_table_unref);
	g_clear_error(&self->open_error);
	g_mutex_clear(&self->open_lock);
	g_cond_clear(&self->open_cond);
	g_mutex_clear(&self->guest_lock);

	G_OBJECT_CLASS(lf_server_accounts_parent_class)->finalize(object);
}

static void
lf_server_accounts_class_init(LfServerAccountsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_server_accounts_dispose;
	object_class->finalize = lf_server_accounts_finalize;
}

static void
lf_server_accounts_init(LfServerAccounts *self)
{
	g_mutex_init(&self->open_lock);
	g_cond_init(&self->open_cond);
	g_mutex_init(&self->guest_lock);
	self->guests = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, guest_free);
	self->jobs = g_async_queue_new();
}

LfServerAccounts *
lf_server_accounts_new(
	LfServerConfig  *config,
	const gchar     *store_location,
	GError         **error
){
	g_autoptr(LfServerAccounts) self = NULL;
	GError *open_error;

	g_return_val_if_fail(LF_IS_SERVER_CONFIG(config), NULL);
	g_return_val_if_fail(store_location != NULL, NULL);

	self = (LfServerAccounts *)g_object_new(LF_TYPE_SERVER_ACCOUNTS, NULL);
	self->config = (LfServerConfig *)g_object_ref(config);
	self->store_location = g_strdup(store_location);
	self->worker = g_thread_new("lf-accounts", worker_main, self);

	/* wait for the worker to open the store: a bad store fails here */
	g_mutex_lock(&self->open_lock);
	while (!self->opened)
		g_cond_wait(&self->open_cond, &self->open_lock);
	open_error = self->open_error;
	self->open_error = NULL;
	g_mutex_unlock(&self->open_lock);
	if (open_error != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "account store: %s", open_error->message);
		g_error_free(open_error);
		return NULL;
	}
	return g_steal_pointer(&self);
}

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
){
	Job *job;

	g_return_if_fail(LF_IS_SERVER_ACCOUNTS(self));

	job = job_new(JOB_AUTHENTICATE);
	job->mode = mode;
	job->account = g_strdup(account != NULL ? account : "");
	job->secret = g_strdup(secret != NULL ? secret : "");
	job->display_name = g_strdup(display_name != NULL ? display_name : "");
	job->task = g_task_new(self, cancellable, callback, user_data);
	g_task_set_source_tag(job->task, lf_server_accounts_authenticate_async);
	g_async_queue_push(self->jobs, job);
}

LfServerIdentity *
lf_server_accounts_authenticate_finish(
	LfServerAccounts  *self,
	GAsyncResult      *result,
	GError           **error
){
	g_return_val_if_fail(LF_IS_SERVER_ACCOUNTS(self), NULL);
	g_return_val_if_fail(g_task_is_valid(result, self), NULL);

	return (LfServerIdentity *)g_task_propagate_pointer(G_TASK(result), error);
}

/* pushes @job and waits for the worker's answer */
static gboolean
run_blocking(
	LfServerAccounts  *self,
	Job               *job,
	LfServerIdentity **identity,
	GError           **error
){
	gboolean ok;

	g_async_queue_push(self->jobs, job);
	g_mutex_lock(&job->lock);
	while (!job->done)
		g_cond_wait(&job->cond, &job->lock);
	g_mutex_unlock(&job->lock);

	ok = job->ok;
	if (identity != NULL)
		*identity = g_steal_pointer(&job->identity);
	if (!ok && job->error != NULL)
		g_propagate_error(error, g_steal_pointer(&job->error));
	job_free(job);
	return ok;
}

LfServerIdentity *
lf_server_accounts_authenticate(
	LfServerAccounts  *self,
	LfOnlineMode       mode,
	const gchar       *account,
	const gchar       *secret,
	const gchar       *display_name,
	GError           **error
){
	LfServerIdentity *identity;
	Job *job;

	g_return_val_if_fail(LF_IS_SERVER_ACCOUNTS(self), NULL);

	job = job_new(JOB_AUTHENTICATE);
	job->mode = mode;
	job->account = g_strdup(account != NULL ? account : "");
	job->secret = g_strdup(secret != NULL ? secret : "");
	job->display_name = g_strdup(display_name != NULL ? display_name : "");
	identity = NULL;
	if (!run_blocking(self, job, &identity, error))
		return NULL;
	return identity;
}

gboolean
lf_server_accounts_create(
	LfServerAccounts  *self,
	const gchar       *account,
	const gchar       *password,
	GError           **error
){
	Job *job;

	g_return_val_if_fail(LF_IS_SERVER_ACCOUNTS(self), FALSE);

	job = job_new(JOB_CREATE);
	job->account = g_strdup(account != NULL ? account : "");
	job->secret = g_strdup(password != NULL ? password : "");
	return run_blocking(self, job, NULL, error);
}

gboolean
lf_server_accounts_set_banned(
	LfServerAccounts  *self,
	const gchar       *account,
	gboolean           banned,
	GError           **error
){
	Job *job;

	g_return_val_if_fail(LF_IS_SERVER_ACCOUNTS(self), FALSE);

	job = job_new(JOB_BAN);
	job->account = g_strdup(account != NULL ? account : "");
	job->banned = banned;
	return run_blocking(self, job, NULL, error);
}

void
lf_server_accounts_revoke(
	LfServerAccounts *self,
	const gchar      *token
){
	Job *job;

	g_return_if_fail(LF_IS_SERVER_ACCOUNTS(self));
	if (token == NULL || token[0] == '\0')
		return;

	job = job_new(JOB_REVOKE);
	job->secret = g_strdup(token);
	g_async_queue_push(self->jobs, job);
}

guint
lf_server_accounts_get_guest_count(LfServerAccounts *self)
{
	GHashTableIter iter;
	gpointer value;
	guint count;
	gint64 now;

	g_return_val_if_fail(LF_IS_SERVER_ACCOUNTS(self), 0);

	now = now_seconds(self);
	count = 0;
	g_mutex_lock(&self->guest_lock);
	g_hash_table_iter_init(&iter, self->guests);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (((Guest *)value)->expires > now)
			count++;
		else
			g_hash_table_iter_remove(&iter);
	}
	g_mutex_unlock(&self->guest_lock);
	return count;
}

void
lf_server_accounts_set_clock_offset(
	LfServerAccounts *self,
	gint64            seconds
){
	g_return_if_fail(LF_IS_SERVER_ACCOUNTS(self));

	g_mutex_lock(&self->guest_lock);
	self->clock_offset = seconds;
	g_mutex_unlock(&self->guest_lock);
}
