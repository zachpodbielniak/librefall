/*
 * librefall-mcp.c - an MCP client's stdio, relayed to a running game's MCP socket
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.2.  MCP hosts (Claude Code, other agents) start servers
 * as stdio processes; a game serves MCP on a Unix socket (`librefall
 * --mcp`, docs/control/mcp.org).  This program joins the two, the way
 * gowl-mcp does for gowl: stdin goes to the socket, the socket to stdout,
 * byte for byte (MCP's stdio framing is one JSON message per line on
 * both sides), until either end closes.
 *
 * Which game: --socket PATH, else $LIBREFALL_MCP_SOCKET, else
 * --instance NAME (the game's --profile, or pid<N>), else the only game
 * serving.  --spawn starts a game of its own first (`librefall --mcp
 * --mcp-socket ...` plus the arguments after `--`), waits for its
 * socket, relays, and stops it when the client goes away: one agent,
 * one character, one process tree.
 */

#include <librefall.h>

#include <signal.h>
#include <string.h>
#include <unistd.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#include <gio/gunixinputstream.h>
#include <gio/gunixoutputstream.h>
#include <gio/gunixsocketaddress.h>

/* exit statuses */
#define EXIT_OK      (0)
#define EXIT_USAGE   (2)
#define EXIT_NO_GAME (3)
#define EXIT_SPAWN   (4)

/* seconds --spawn waits for the game's socket */
#define SPAWN_WAIT_DEFAULT (120)

static gchar    *opt_socket = NULL;
static gchar    *opt_instance = NULL;
static gboolean  opt_list = FALSE;
static gboolean  opt_spawn = FALSE;
static gboolean  opt_keep = FALSE;
static gint      opt_wait = SPAWN_WAIT_DEFAULT;
static gchar    *opt_game = NULL;
static gboolean  opt_version = FALSE;
static gboolean  opt_license = FALSE;

static GOptionEntry entries[] = {
	{ "socket", 's', 0, G_OPTION_ARG_FILENAME, &opt_socket,
	  "The game's MCP socket (default: $LIBREFALL_MCP_SOCKET, the --instance's, or the only game serving)",
	  "PATH" },
	{ "instance", 'i', 0, G_OPTION_ARG_STRING, &opt_instance,
	  "The game to attach to: its --profile name, or pid<N>", "NAME" },
	{ "list", 'l', 0, G_OPTION_ARG_NONE, &opt_list,
	  "List the games serving MCP (instance and socket, one per line) and exit", NULL },
	{ "spawn", 0, 0, G_OPTION_ARG_NONE, &opt_spawn,
	  "Start a game for this client (librefall --mcp plus the arguments after --) and relay to it", NULL },
	{ "keep", 0, 0, G_OPTION_ARG_NONE, &opt_keep,
	  "With --spawn: leave the game running when the client goes away", NULL },
	{ "wait", 0, 0, G_OPTION_ARG_INT, &opt_wait,
	  "With --spawn: seconds to wait for the game's socket (default 120)", "SECONDS" },
	{ "game", 0, 0, G_OPTION_ARG_FILENAME, &opt_game,
	  "With --spawn: the librefall executable (default: the one beside this program, else PATH)", "PATH" },
	{ "version", 'V', 0, G_OPTION_ARG_NONE, &opt_version,
	  "Print the version and exit", NULL },
	{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license,
	  "Print license information and exit", NULL },
	{ NULL }
};

static const gchar description[] =
	"Relays an MCP client's standard input and output to a librefall game's MCP socket,\n"
	"so an agent host that starts MCP servers as commands can play a character.\n"
	"Exit status: 0 ok, 2 usage, 3 no game to attach to, 4 --spawn failed.\n"
	"\n"
	"Examples:\n"
	"  librefall --profile wren --mcp &          # a windowed game serving MCP\n"
	"  librefall-mcp --instance wren             # an MCP client's command for it\n"
	"  librefall-mcp --list\n"
	"  librefall-mcp --spawn -- --profile scout --headless --load quick\n"
	"  claude mcp add librefall-wren -- librefall-mcp --instance wren\n"
	"  LIBREFALL_MCP_SOCKET=/run/user/1000/librefall/mcp/wren.sock librefall-mcp\n";

static const gchar license_text[] =
	"librefall-mcp - part of librefall\n"
	"Copyright (C) 2026 Zach Podbielniak\n"
	"License AGPLv3+: GNU AGPL version 3 or later <https://www.gnu.org/licenses/agpl.html>\n"
	"This is free software: you are free to change and redistribute it.\n"
	"There is NO WARRANTY, to the extent permitted by law.\n";

/* ------------------------------------------------------------------ */
/* finding the game                                                     */

/* ".../mcp/wren.sock" -> "wren" */
static gchar *
instance_of(const gchar *path)
{
	g_autofree gchar *base = NULL;

	base = g_path_get_basename(path);
	if (g_str_has_suffix(base, ".sock"))
		return g_strndup(base, strlen(base) - 5);
	return g_steal_pointer(&base);
}

static gint
list_games(void)
{
	g_autoptr(GPtrArray) games = NULL;
	guint i;

	games = lf_mcp_list_instances();
	for (i = 0; i < games->len; i++) {
		g_autofree gchar *name = NULL;

		name = instance_of((const gchar *)g_ptr_array_index(games, i));
		g_print("%s\t%s\n", name, (const gchar *)g_ptr_array_index(games, i));
	}
	return EXIT_OK;
}

/* the socket to relay to, or NULL with the reason printed */
static gchar *
choose_socket(void)
{
	g_autoptr(GPtrArray) games = NULL;
	guint i;

	if (opt_socket != NULL)
		return g_strdup(opt_socket);
	if (g_getenv(LF_MCP_SOCKET_ENV) != NULL && *g_getenv(LF_MCP_SOCKET_ENV) != '\0')
		return g_strdup(g_getenv(LF_MCP_SOCKET_ENV));
	if (opt_instance != NULL)
		return lf_mcp_default_socket_path(opt_instance);

	games = lf_mcp_list_instances();
	if (games->len == 1)
		return g_strdup((const gchar *)g_ptr_array_index(games, 0));
	if (games->len == 0) {
		g_printerr("librefall-mcp: no game is serving MCP (start one with librefall --mcp, "
		           "or use --spawn)\n");
		return NULL;
	}
	g_printerr("librefall-mcp: %u games are serving MCP; pick one with --instance:\n", games->len);
	for (i = 0; i < games->len; i++) {
		g_autofree gchar *name = NULL;

		name = instance_of((const gchar *)g_ptr_array_index(games, i));
		g_printerr("  %s\n", name);
	}
	return NULL;
}

static GSocketConnection *
connect_to(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GSocketClient) client = NULL;
	g_autoptr(GSocketAddress) address = NULL;

	address = g_unix_socket_address_new(path);
	client = g_socket_client_new();
	return g_socket_client_connect(client, G_SOCKET_CONNECTABLE(address), NULL, error);
}

/* ------------------------------------------------------------------ */
/* --spawn                                                              */

/* the librefall beside this program, else the one on PATH */
static gchar *
find_game(void)
{
	g_autofree gchar *self_path = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *beside = NULL;

	if (opt_game != NULL)
		return g_strdup(opt_game);
	self_path = g_file_read_link("/proc/self/exe", NULL);
	if (self_path != NULL) {
		dir = g_path_get_dirname(self_path);
		beside = g_build_filename(dir, "librefall", NULL);
		if (g_file_test(beside, G_FILE_TEST_IS_EXECUTABLE))
			return g_steal_pointer(&beside);
	}
	return g_find_program_in_path("librefall");
}

/*
 * spawn_game:
 * Starts the game serving MCP on @path, its stdout sent to our stderr
 * (our stdout belongs to the MCP client), and waits until the socket
 * answers or the game exits.
 */
static GSubprocess *
spawn_game(
	const gchar  *path,
	gchar       **args,
	GError      **error
){
	g_autoptr(GSubprocessLauncher) launcher = NULL;
	g_autoptr(GSubprocess) game = NULL;
	g_autoptr(GPtrArray) argv = NULL;
	g_autofree gchar *program = NULL;
	gint64 deadline;
	gint i;

	program = find_game();
	if (program == NULL) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "no librefall executable (give --game)");
		return NULL;
	}
	argv = g_ptr_array_new();
	g_ptr_array_add(argv, program);
	g_ptr_array_add(argv, (gpointer)"--mcp");
	g_ptr_array_add(argv, (gpointer)"--mcp-socket");
	g_ptr_array_add(argv, (gpointer)path);
	for (i = 0; args != NULL && args[i] != NULL; i++)
		g_ptr_array_add(argv, args[i]);
	g_ptr_array_add(argv, NULL);

	launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDIN_PIPE);
	g_subprocess_launcher_take_stdout_fd(launcher, dup(STDERR_FILENO));
	game = g_subprocess_launcher_spawnv(launcher, (const gchar * const *)argv->pdata, error);
	if (game == NULL)
		return NULL;

	deadline = g_get_monotonic_time() + (gint64)MAX(opt_wait, 1) * G_USEC_PER_SEC;
	while (g_get_monotonic_time() < deadline) {
		g_autoptr(GSocketConnection) probe = NULL;

		if (g_file_test(path, G_FILE_TEST_EXISTS) && (probe = connect_to(path, NULL)) != NULL) {
			g_io_stream_close(G_IO_STREAM(probe), NULL, NULL);
			return g_steal_pointer(&game);
		}
		/* a game that exited (bad arguments, no data) will not serve */
		while (g_main_context_iteration(NULL, FALSE))
			;
		/* the identifier goes once the child is reaped */
		if (g_subprocess_get_identifier(game) == NULL)
			break;
		g_usleep(G_USEC_PER_SEC / 10);
	}
	g_subprocess_force_exit(game);
	g_set_error(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT,
	            "the game did not open its MCP socket %s within %d seconds", path, opt_wait);
	return NULL;
}

/* ------------------------------------------------------------------ */
/* the relay                                                            */

typedef struct {
	GMainLoop         *loop;
	GSocketConnection *connection;
	gboolean           client_done;   /* stdin reached its end */
	gboolean           game_done;     /* the socket reached its end */
	gint               status;
} Relay;

/* the client is done: the socket's write side ends, replies still come */
static void
on_client_spliced(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Relay *relay;
	g_autoptr(GError) error = NULL;
	GSocket *socket;

	relay = (Relay *)user_data;
	if (g_output_stream_splice_finish(G_OUTPUT_STREAM(source), result, &error) < 0)
		g_debug("librefall-mcp: client side: %s", error->message);
	relay->client_done = TRUE;
	socket = g_socket_connection_get_socket(relay->connection);
	g_socket_shutdown(socket, FALSE, TRUE, NULL);
	if (relay->game_done)
		g_main_loop_quit(relay->loop);
}

/* the game closed the socket (it quit, or stopped serving): we are done */
static void
on_game_spliced(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Relay *relay;
	g_autoptr(GError) error = NULL;

	relay = (Relay *)user_data;
	if (g_output_stream_splice_finish(G_OUTPUT_STREAM(source), result, &error) < 0) {
		g_printerr("librefall-mcp: %s\n", error->message);
		relay->status = EXIT_NO_GAME;
	}
	relay->game_done = TRUE;
	g_main_loop_quit(relay->loop);
}

static gboolean
on_signal(gpointer user_data)
{
	g_main_loop_quit(((Relay *)user_data)->loop);
	return G_SOURCE_CONTINUE;
}

static gint
relay_to(const gchar *path)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GMainLoop) loop = NULL;
	g_autoptr(GInputStream) in = NULL;
	g_autoptr(GOutputStream) out = NULL;
	Relay relay;

	memset(&relay, 0, sizeof(relay));
	relay.connection = connect_to(path, &error);
	if (relay.connection == NULL) {
		g_printerr("librefall-mcp: no game answers on %s: %s\n", path, error->message);
		return EXIT_NO_GAME;
	}
	loop = g_main_loop_new(NULL, FALSE);
	relay.loop = loop;
	relay.status = EXIT_OK;

	/* stdin -> socket, socket -> stdout; neither end closes our fds */
	in = g_unix_input_stream_new(STDIN_FILENO, FALSE);
	out = g_unix_output_stream_new(STDOUT_FILENO, FALSE);
	g_output_stream_splice_async(g_io_stream_get_output_stream(G_IO_STREAM(relay.connection)), in,
	                             G_OUTPUT_STREAM_SPLICE_NONE, G_PRIORITY_DEFAULT, NULL, on_client_spliced, &relay);
	g_output_stream_splice_async(out, g_io_stream_get_input_stream(G_IO_STREAM(relay.connection)),
	                             G_OUTPUT_STREAM_SPLICE_NONE, G_PRIORITY_DEFAULT, NULL, on_game_spliced, &relay);
	g_unix_signal_add(SIGINT, on_signal, &relay);
	g_unix_signal_add(SIGTERM, on_signal, &relay);
	g_main_loop_run(loop);
	g_io_stream_close(G_IO_STREAM(relay.connection), NULL, NULL);
	g_clear_object(&relay.connection);
	return relay.status;
}

int
main(
	int   argc,
	char *argv[]
){
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GSubprocess) game = NULL;
	g_autofree gchar *path = NULL;
	gchar **rest;
	gint status;

	/* our stdout is the MCP client's: diagnostics go to stderr */
	signal(SIGPIPE, SIG_IGN);
	context = g_option_context_new("[-- LIBREFALL-OPTIONS...] - relay an MCP client to a librefall game");
	g_option_context_add_main_entries(context, entries, NULL);
	g_option_context_set_description(context, description);
	if (!g_option_context_parse(context, &argc, &argv, &error)) {
		g_printerr("librefall-mcp: %s\n", error->message);
		return EXIT_USAGE;
	}
	if (opt_license) {
		g_print("%s", license_text);
		return EXIT_OK;
	}
	if (opt_version) {
		g_print("librefall-mcp %s\n", LF_VERSION_STRING);
		return EXIT_OK;
	}
	if (opt_list)
		return list_games();

	/* GOption leaves "--" in argv[1] when it was given */
	rest = argv + 1;
	if (rest[0] != NULL && g_str_equal(rest[0], "--"))
		rest++;
	if (!opt_spawn && rest[0] != NULL) {
		g_printerr("librefall-mcp: unexpected argument %s (game options need --spawn)\n", rest[0]);
		return EXIT_USAGE;
	}

	if (opt_spawn) {
		g_autofree gchar *name = NULL;

		/* the game's own socket: the given one, or one named for this relay */
		name = g_strdup_printf("spawn%d", (gint)getpid());
		path = opt_socket != NULL ? g_strdup(opt_socket) : lf_mcp_default_socket_path(name);
		game = spawn_game(path, rest, &error);
		if (game == NULL) {
			g_printerr("librefall-mcp: --spawn: %s\n", error->message);
			return EXIT_SPAWN;
		}
	} else {
		path = choose_socket();
		if (path == NULL)
			return EXIT_NO_GAME;
	}

	status = relay_to(path);
	if (game != NULL && !opt_keep) {
		/* the game saves nothing it was not told to: a plain stop; a game
		 * stopped by a signal leaves its socket file, which was ours */
		g_subprocess_send_signal(game, SIGTERM);
		g_subprocess_wait(game, NULL, NULL);
		if (g_file_test(path, G_FILE_TEST_EXISTS) && opt_socket == NULL)
			g_unlink(path);
	}
	return status;
}
