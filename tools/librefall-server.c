/*
 * librefall-server.c - the librefall realm server
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  A thin program around #LfServer: the options and the
 * server's YAML configuration, certificate generation, account
 * administration, and a main loop that stops cleanly on SIGINT / SIGTERM
 * (every player told, every profile and the realm saved).  See
 * docs/online/server-admin.org.
 */

#include <librefall.h>
#include "online/lf-server-world-private.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <glib-unix.h>
#include <unistd.h>
#include <glib/gstdio.h>

/* exit statuses */
#define EXIT_OK      (0)
#define EXIT_USAGE   (2)
#define EXIT_CONFIG  (3)
#define EXIT_START   (4)
#define EXIT_ADMIN   (5)
#define EXIT_SANDBOX (6)

static gchar   *opt_config = NULL;
static gchar  **opt_set = NULL;
static gint     opt_port = -1;
static gchar   *opt_bind = NULL;
static gchar   *opt_store = NULL;
static gchar   *opt_realm = NULL;
static gchar   *opt_cert = NULL;
static gchar   *opt_key = NULL;
static gboolean opt_print_config = FALSE;
static gchar   *opt_generate_cert = NULL;
static gint     opt_days = 365;
static gchar   *opt_create_account = NULL;
static gchar   *opt_ban = NULL;
static gchar   *opt_unban = NULL;
static gchar   *opt_set_role = NULL;
static gboolean opt_no_console = FALSE;
static gboolean opt_sandbox = FALSE;
static gboolean opt_sandbox_optional = FALSE;
static gboolean opt_version = FALSE;
static gboolean opt_license = FALSE;

static GOptionEntry entries[] = {
	{ "config", 'c', 0, G_OPTION_ARG_FILENAME, &opt_config,
	  "The server's YAML configuration (default: $XDG_CONFIG_HOME/librefall-server/server.yaml when it exists)",
	  "FILE" },
	{ "set", 0, 0, G_OPTION_ARG_STRING_ARRAY, &opt_set,
	  "Set one configuration key (repeatable), e.g. --set max-players=32", "KEY=VALUE" },
	{ "port", 'p', 0, G_OPTION_ARG_INT, &opt_port,
	  "The TCP port (0: any free port)", "PORT" },
	{ "bind", 'b', 0, G_OPTION_ARG_STRING, &opt_bind,
	  "The address to listen on", "ADDRESS" },
	{ "store", 's', 0, G_OPTION_ARG_STRING, &opt_store,
	  "The store: a SQLite file, or postgres:CONNINFO", "LOCATION" },
	{ "realm", 'r', 0, G_OPTION_ARG_STRING, &opt_realm,
	  "The realm's name", "NAME" },
	{ "tls-cert", 0, 0, G_OPTION_ARG_FILENAME, &opt_cert,
	  "The PEM certificate", "FILE" },
	{ "tls-key", 0, 0, G_OPTION_ARG_FILENAME, &opt_key,
	  "The PEM private key", "FILE" },
	{ "print-config", 0, 0, G_OPTION_ARG_NONE, &opt_print_config,
	  "Print the effective configuration as YAML and exit", NULL },
	{ "generate-cert", 0, 0, G_OPTION_ARG_STRING, &opt_generate_cert,
	  "Write a self-signed certificate for HOST to --tls-cert / --tls-key (default: next to the configuration) and exit",
	  "HOST" },
	{ "days", 0, 0, G_OPTION_ARG_INT, &opt_days,
	  "Validity of --generate-cert, in days (default 365)", "DAYS" },
	{ "create-account", 0, 0, G_OPTION_ARG_STRING, &opt_create_account,
	  "Create an account (password from $LIBREFALL_SERVER_PASSWORD or one line on stdin) and exit",
	  "ACCOUNT" },
	{ "ban", 0, 0, G_OPTION_ARG_STRING, &opt_ban,
	  "Ban an account (ends its sessions) and exit", "ACCOUNT" },
	{ "unban", 0, 0, G_OPTION_ARG_STRING, &opt_unban,
	  "Lift a ban and exit", "ACCOUNT" },
	{ "set-role", 0, 0, G_OPTION_ARG_STRING, &opt_set_role,
	  "Give an account a role (player, moderator, admin) and exit", "ACCOUNT=ROLE" },
	{ "no-console", 0, 0, G_OPTION_ARG_NONE, &opt_no_console,
	  "Do not read staff commands from standard input", NULL },
	{ "sandbox", 0, 0, G_OPTION_ARG_NONE, &opt_sandbox,
	  "Run sandboxed once listening (Landlock, seccomp, no_new_privs): only the listen port binds, only the store's directory is writable, no programs",
	  NULL },
	{ "sandbox-optional", 0, 0, G_OPTION_ARG_NONE, &opt_sandbox_optional,
	  "With --sandbox: on a kernel without Landlock, run with no_new_privs and seccomp only instead of refusing to start",
	  NULL },
	{ "version", 'V', 0, G_OPTION_ARG_NONE, &opt_version,
	  "Print the version and the protocol version and exit", NULL },
	{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license,
	  "Print license information and exit", NULL },
	{ NULL, 0, 0, G_OPTION_ARG_NONE, NULL, NULL, NULL }
};

static const gchar description[] =
	"Runs a librefall realm: players connect with the game's online feature\n"
	"(features: online: true) over TLS.  Exit status: 0 ok, 2 usage, 3 configuration,\n"
	"4 the server could not start, 5 an administration command failed,\n"
	"6 --sandbox could not be applied.\n"
	"\n"
	"Examples:\n"
	"  librefall-server --generate-cert play.example.org\n"
	"  librefall-server --realm \"Iliac Bay\" --port 7710\n"
	"  librefall-server --config /etc/librefall/server.yaml --set max-players=128\n"
	"  librefall-server --store postgres:'host=db dbname=realm sslmode=verify-full'\n"
	"  LIBREFALL_SERVER_PASSWORD='long secret phrase' librefall-server --create-account wren\n"
	"  librefall-server --print-config > server.yaml\n"
	"  librefall-server --set-role wren=admin\n"
	"  librefall-server --sandbox --store /srv/realm/realm.db --no-console\n"
	"  librefall-server --set mods-dir=/srv/realm/mods --set mods-allow=example-server-lua\n"
	"\n"
	"While it runs, every line on standard input is a console command (unless\n"
	"--no-console): the staff's who, kick, mute, unmute, ban, unban, role, announce,\n"
	"reports, report, close; mods and the commands of the server's mods\n"
	"(docs/online/server-mods.org); help; stop.\n";

static const gchar license_text[] =
	"librefall-server - part of librefall\n"
	"Copyright (C) 2026 Zach Podbielniak\n"
	"License AGPLv3+: GNU AGPL version 3 or later <https://www.gnu.org/licenses/agpl.html>\n"
	"This is free software: you are free to change and redistribute it.\n"
	"There is NO WARRANTY, to the extent permitted by law.\n"
	"A public server must offer its source to its users (AGPL section 13).\n";

static gchar *
config_dir(void)
{
	return g_build_filename(g_get_user_config_dir(), "librefall-server", NULL);
}

/* the configuration: defaults < YAML < --set < the dedicated flags */
static LfServerConfig *
build_config(GError **error)
{
	g_autoptr(LfServerConfig) config = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *fallback = NULL;
	guint i;

	config = lf_server_config_new();
	dir = config_dir();
	fallback = g_build_filename(dir, "server.yaml", NULL);
	if (opt_config != NULL) {
		if (!lf_server_config_load_file(config, opt_config, error))
			return NULL;
	} else if (g_file_test(fallback, G_FILE_TEST_IS_REGULAR)) {
		if (!lf_server_config_load_file(config, fallback, error))
			return NULL;
	}

	for (i = 0; opt_set != NULL && opt_set[i] != NULL; i++) {
		g_auto(GStrv) pair = NULL;

		pair = g_strsplit(opt_set[i], "=", 2);
		if (g_strv_length(pair) != 2) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "--set %s: expected KEY=VALUE",
			            opt_set[i]);
			return NULL;
		}
		if (!lf_server_config_set_from_string(config, g_strstrip(pair[0]), pair[1], error))
			return NULL;
	}

	if (opt_port >= 0) {
		if (opt_port > 65535) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "--port %d: not a port", opt_port);
			return NULL;
		}
		g_object_set(config, "port", (guint)opt_port, NULL);
	}
	if (opt_bind != NULL)
		g_object_set(config, "bind", opt_bind, NULL);
	if (opt_store != NULL)
		g_object_set(config, "store", opt_store, NULL);
	if (opt_realm != NULL)
		g_object_set(config, "realm-name", opt_realm, NULL);
	if (opt_cert != NULL)
		g_object_set(config, "tls-certificate", opt_cert, NULL);
	if (opt_key != NULL)
		g_object_set(config, "tls-key", opt_key, NULL);
	return g_steal_pointer(&config);
}

static gint
generate_cert(LfServerConfig *config)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *cert = NULL;
	g_autofree gchar *key = NULL;

	dir = config_dir();
	cert = g_strdup(lf_server_config_get_tls_certificate(config));
	key = g_strdup(lf_server_config_get_tls_key(config));
	if (cert[0] == '\0') {
		g_free(cert);
		cert = g_build_filename(dir, "cert.pem", NULL);
	}
	if (key[0] == '\0') {
		g_free(key);
		key = g_build_filename(dir, "key.pem", NULL);
	}
	if (opt_days <= 0) {
		g_printerr("librefall-server: --days must be positive\n");
		return EXIT_USAGE;
	}
	g_mkdir_with_parents(dir, 0700);
	if (!lf_online_tls_generate_self_signed(opt_generate_cert, (guint)opt_days, cert, key, &error)) {
		g_printerr("librefall-server: %s\n", error->message);
		return EXIT_ADMIN;
	}
	g_print("Certificate: %s\nKey:         %s\n"
	        "Players trust it with online.ca-file: %s (or a copy of it).\n"
	        "Use it with tls-certificate / tls-key in server.yaml, or --tls-cert / --tls-key.\n",
	        cert, key, cert);
	return EXIT_OK;
}

/* the password of --create-account, never from the command line */
static gchar *
read_password(void)
{
	const gchar *env;
	gchar line[1100];
	gsize len;

	env = g_getenv("LIBREFALL_SERVER_PASSWORD");
	if (env != NULL && env[0] != '\0')
		return g_strdup(env);
	if (isatty(0))
		g_printerr("Password (12 or more characters): ");
	if (fgets(line, sizeof(line), stdin) == NULL)
		return NULL;
	len = strlen(line);
	while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
		line[--len] = '\0';
	return g_strdup(line);
}

static gint
administer(LfServerConfig *config)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfServerAccounts) accounts = NULL;
	g_autofree gchar *store = NULL;
	gboolean ok;

	store = g_strdup(lf_server_config_get_store(config));
	if (store[0] == '\0') {
		g_free(store);
		store = lf_server_config_get_default_store();
	}
	if (!g_str_has_prefix(store, "postgres:") && g_strcmp0(store, ":memory:") != 0) {
		g_autofree gchar *dir = g_path_get_dirname(store);

		g_mkdir_with_parents(dir, 0700);
	}
	accounts = lf_server_accounts_new(config, store, &error);
	if (accounts == NULL) {
		g_printerr("librefall-server: %s\n", error->message);
		return EXIT_ADMIN;
	}

	if (opt_create_account != NULL) {
		g_autofree gchar *password = NULL;

		password = read_password();
		if (password == NULL) {
			g_printerr("librefall-server: no password given\n");
			return EXIT_ADMIN;
		}
		ok = lf_server_accounts_create(accounts, opt_create_account, password, &error);
		memset(password, 0, strlen(password));
		if (ok)
			g_print("Account %s created.\n", opt_create_account);
	} else {
		const gchar *account;

		account = opt_ban != NULL ? opt_ban : opt_unban;
		ok = lf_server_accounts_set_banned(accounts, account, opt_ban != NULL, &error);
		if (ok)
			g_print("Account %s %s.\n", account, opt_ban != NULL ? "banned" : "unbanned");
	}
	if (!ok) {
		g_printerr("librefall-server: %s\n", error->message);
		return EXIT_ADMIN;
	}
	return EXIT_OK;
}

/* --set-role ACCOUNT=ROLE: the profile's role, written to the store; an
 * account that never played gets a record with its id as the name */
static gint
set_role(LfServerConfig *config)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfServerStore) store = NULL;
	g_autoptr(GVariant) profile = NULL;
	g_autofree gchar *location = NULL;
	g_auto(GStrv) parts = NULL;
	GVariantDict dict;
	gint role;

	parts = g_strsplit(opt_set_role, "=", 2);
	if (g_strv_length(parts) != 2 || !lf_online_account_is_valid(parts[0]) ||
	    !lf_enum_from_nick(LF_TYPE_ONLINE_ROLE, parts[1], &role)) {
		g_printerr("librefall-server: --set-role takes ACCOUNT=player|moderator|admin\n");
		return EXIT_USAGE;
	}
	location = g_strdup(lf_server_config_get_store(config));
	if (location[0] == '\0') {
		g_free(location);
		location = lf_server_config_get_default_store();
	}
	store = lf_server_store_new(location, &error);
	if (store == NULL) {
		g_printerr("librefall-server: %s\n", error->message);
		return EXIT_ADMIN;
	}
	profile = lf_server_store_load_account_section(store, parts[0], "profile", &error);
	if (profile == NULL && !g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND)) {
		g_printerr("librefall-server: %s\n", error->message);
		return EXIT_ADMIN;
	}
	g_variant_dict_init(&dict, profile);
	if (profile == NULL)
		g_variant_dict_insert(&dict, "display-name", "s", parts[0]);
	g_variant_dict_insert(&dict, "role", "s", parts[1]);
	g_clear_error(&error);
	if (!lf_server_store_save_account(store, parts[0], g_variant_dict_end(&dict), &error)) {
		g_printerr("librefall-server: %s\n", error->message);
		return EXIT_ADMIN;
	}
	g_print("Account %s is now %s.\n", parts[0], parts[1]);
	return EXIT_OK;
}

/*
 * The server console: every line on standard input is a console command.
 * The staff's commands (who, kick, mute, ...; U16.2) go to the realm's
 * presence, everything else to the server mods (mods and the mods' own
 * console commands; U16.5); help lists both, stop ends the server.  End
 * of input (a daemon's /dev/null) stops reading, never the server.
 */
typedef struct {
	LfServer  *server;   /* borrowed: main() outlives the console */
	GMainLoop *loop;
} Console;

/* one console line; the answer goes to standard output */
static void
console_line(
	Console     *console,
	const gchar *line
){
	g_autofree gchar *reply = NULL;
	g_autofree gchar *output = NULL;
	g_autoptr(GError) error = NULL;
	LfServerSocial *social;
	LfServerMods *mods;

	social = lf_server_get_social(console->server);
	mods = lf_server_get_mods(console->server);
	if (g_ascii_strcasecmp(line, "help") == 0) {
		reply = lf_server_social_console(social, "help");
		g_print("%s\n", reply);
		if (mods != NULL && lf_server_mods_run_command(mods, NULL, "help", &output, NULL))
			g_print("%s\n", output != NULL ? output : "");
		return;
	}
	if (lf_server_social_console_handles(line)) {
		reply = lf_server_social_console(social, line);
		g_print("%s\n", reply);
		return;
	}
	if (mods == NULL) {
		g_print("error: unknown command (help lists them)\n");
		return;
	}
	if (lf_server_mods_run_command(mods, NULL, line, &output, &error))
		g_print("%s\n", output != NULL ? output : "ok");
	else
		g_print("error: %s\n", error->message);
}

static gboolean
on_console(
	GIOChannel   *channel,
	GIOCondition  condition,
	gpointer      user_data
){
	g_autofree gchar *line = NULL;
	g_autoptr(GError) error = NULL;
	Console *console;
	GIOStatus status;

	console = (Console *)user_data;
	if ((condition & (G_IO_IN | G_IO_PRI)) == 0)
		return G_SOURCE_REMOVE;
	status = g_io_channel_read_line(channel, &line, NULL, NULL, &error);
	if (status == G_IO_STATUS_EOF || status == G_IO_STATUS_ERROR) {
		/* no more input (a daemon's /dev/null): the server goes on */
		if (error != NULL)
			g_message("librefall-server: console: %s", error->message);
		return G_SOURCE_REMOVE;
	}
	if (line == NULL)
		return G_SOURCE_CONTINUE;
	g_strstrip(line);
	if (line[0] == '\0')
		return G_SOURCE_CONTINUE;
	if (!g_utf8_validate(line, -1, NULL)) {
		g_print("error: the console takes UTF-8 lines\n");
		return G_SOURCE_CONTINUE;
	}
	if (g_strcmp0(line, "stop") == 0 || g_strcmp0(line, "quit") == 0) {
		g_main_loop_quit(console->loop);
		return G_SOURCE_REMOVE;
	}
	console_line(console, line);
	return G_SOURCE_CONTINUE;
}

/*
 * apply_sandbox:
 * --sandbox (M16): once the server listens and its certificate, key,
 * store and mods are loaded, the lock goes on: only the listen port
 * binds, only the store's directory is writable, the configuration and
 * mods-dir stay readable, no programs (lf_sandbox_new_server_policy_for()).
 */
static gboolean
apply_sandbox(LfServer *server)
{
	g_autoptr(LrgSandbox) policy = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *fallback = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *state = NULL;
	const gchar *config_file;

	config_file = opt_config;
	if (config_file == NULL) {
		dir = config_dir();
		fallback = g_build_filename(dir, "server.yaml", NULL);
		if (g_file_test(fallback, G_FILE_TEST_IS_REGULAR))
			config_file = fallback;
	}
	policy = lf_sandbox_new_server_policy_for(server, config_file, !opt_sandbox_optional);
	if (!lf_sandbox_apply(policy, &error)) {
		g_printerr("librefall-server: %s\n", error->message);
		return FALSE;
	}
	state = lf_sandbox_get_server_state_dir(server);
	g_print("librefall-server: sandboxed (Landlock ABI %d%s): port %u only, writes to %s only\n",
	        lrg_sandbox_get_applied_abi(policy),
	        lrg_sandbox_get_threads_synced(policy) ? "" : ", earlier threads unrestricted",
	        lf_server_get_port(server), state);
	return TRUE;
}

static gboolean
on_signal(gpointer user_data)
{
	GMainLoop *loop;

	loop = (GMainLoop *)user_data;
	g_message("librefall-server: stopping");
	g_main_loop_quit(loop);
	return G_SOURCE_REMOVE;
}

int
main(
	int   argc,
	char *argv[]
){
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfServerConfig) config = NULL;
	g_autoptr(LfServer) server = NULL;
	g_autoptr(GMainLoop) loop = NULL;

	context = g_option_context_new("- run a librefall realm server");
	g_option_context_add_main_entries(context, entries, NULL);
	g_option_context_set_description(context, description);
	if (!g_option_context_parse(context, &argc, &argv, &error)) {
		g_printerr("librefall-server: %s\n", error->message);
		return EXIT_USAGE;
	}
	if (opt_license) {
		g_print("%s", license_text);
		return EXIT_OK;
	}
	if (opt_version) {
		g_print("librefall-server %s (protocol %u, server state format %u)\n", LF_VERSION_STRING,
		        LF_ONLINE_PROTOCOL_VERSION, LF_SERVER_STATE_FORMAT);
		return EXIT_OK;
	}
	if (argc > 1) {
		g_printerr("librefall-server: unexpected argument %s (see --help)\n", argv[1]);
		return EXIT_USAGE;
	}

	config = build_config(&error);
	if (config == NULL) {
		g_printerr("librefall-server: %s\n", error->message);
		return EXIT_CONFIG;
	}
	if (opt_print_config) {
		g_autofree gchar *yaml = lf_server_config_to_yaml(config);

		g_print("%s", yaml);
		return EXIT_OK;
	}
	if (opt_generate_cert != NULL)
		return generate_cert(config);
	if (opt_create_account != NULL || opt_ban != NULL || opt_unban != NULL)
		return administer(config);
	if (opt_set_role != NULL)
		return set_role(config);

	server = lf_server_new(config, &error);
	if (server == NULL) {
		g_printerr("librefall-server: %s\n", error->message);
		return g_error_matches(error, LF_ERROR, LF_ERROR_CONFIG) ? EXIT_CONFIG : EXIT_START;
	}
	/* U17.1: with its own ARENA2 the server builds and runs the rooms */
	if (lf_server_config_get_arena2(config)[0] != '\0') {
		g_autoptr(LfServerSessionSource) source = NULL;

		source = lf_server_session_source_new_for_arena2(lf_server_config_get_arena2(config), &error);
		if (source == NULL) {
			g_printerr("librefall-server: arena2: %s\n", error->message);
			return EXIT_CONFIG;
		}
		lf_server_world_set_room_source(lf_server_get_world(server), LF_SERVER_ROOM_SOURCE(source));
		/* M18: the gather spots and stations of the realm's rooms */
		lf_server_crafting_set_world(lf_server_get_crafting(server), LF_SERVER_CRAFTING_WORLD(source));
		lf_server_world_set_item_templates(lf_server_get_world(server),
		                                   lf_session_get_item_templates(
		                                       lf_server_session_source_get_session(source)));
		/* U17.5: the foes' classic definitions and their spells */
		lf_server_world_set_enemies(lf_server_get_world(server),
		                            lf_session_get_enemies(lf_server_session_source_get_session(source)));
		lf_server_world_set_magic(lf_server_get_world(server),
		                          lf_session_get_magic(lf_server_session_source_get_session(source)));
		/* G1: the exteriors' random encounters are the session's spawns */
		lf_server_world_set_foe_maker(lf_server_get_world(server), lf_server_session_source_foe_maker,
		                              g_object_ref(source), g_object_unref);
		/* G1: the guilds' travel benefits from the install's factions */
		lf_server_world_set_guild_travel_func(lf_server_get_world(server), lf_server_session_source_guild_travel,
		                                      g_object_ref(source), g_object_unref);
		/* M19: the raids' personal loot is rolled from the same templates */
		lf_server_raids_use_item_templates(lf_server_get_raids(server),
		                                   lf_session_get_item_templates(
		                                       lf_server_session_source_get_session(source)));
		/* M19: the raids' planes, wrecked buildings, grounded and default sites */
		lf_server_raids_set_world_source(lf_server_get_raids(server), source);
		/* M19 integration: a finder delve's keeper carries the run's pieces */
		lf_server_finder_set_session_source(lf_server_get_finder(server), source);
		/* the map: the server plans, prices and decides online journeys */
		lf_server_world_set_maps(lf_server_get_world(server),
		                         lf_world_get_maps(lf_session_get_world(
		                             lf_server_session_source_get_session(source))));
		/* M18: the buildings players claim are the towns' real ones */
		lf_server_estate_set_authority(lf_server_get_estate(server),
		                               LF_SERVER_ESTATE_AUTHORITY(source));
	}
	if (!lf_server_start(server, &error)) {
		g_printerr("librefall-server: %s\n", error->message);
		return EXIT_START;
	}
	g_print("librefall-server %s: realm \"%s\" on port %u\n", LF_VERSION_STRING,
	        lf_server_get_realm_name(server), lf_server_get_port(server));
	if (opt_sandbox && !apply_sandbox(server))
		return EXIT_SANDBOX;

	loop = g_main_loop_new(NULL, FALSE);
	g_unix_signal_add(SIGINT, on_signal, loop);
	g_unix_signal_add(SIGTERM, on_signal, loop);
	if (!opt_no_console) {
		Console *console;
		GIOChannel *in;

		console = g_new0(Console, 1);
		console->server = server;
		console->loop = loop;
		in = g_io_channel_unix_new(0);
		/* raw bytes: a line that is not UTF-8 is refused, never converted */
		g_io_channel_set_encoding(in, NULL, NULL);
		g_io_add_watch_full(in, G_PRIORITY_DEFAULT, G_IO_IN | G_IO_PRI | G_IO_HUP | G_IO_ERR,
		                    on_console, console, g_free);
		g_io_channel_unref(in);
	}
	g_main_loop_run(loop);
	lf_server_stop(server);
	return EXIT_OK;
}
