/*
 * lf-dump.c - inspect and export Daggerfall data files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A thin CLI over liblibrefall's format readers.  Each subcommand loads
 * one file, prints a summary, and optionally exports decoded data
 * (textures as PNG, models as Wavefront OBJ) for inspection or as a
 * starting point for mods.  The subcommands live in tools/lf-dump-*.c
 * and are listed in tools/lf-dump.h.
 */

#include "lf-dump.h"

#include <raylib.h>   /* SetTraceLogLevel: graylib only exposes it via GrlApplication */

#include <stdio.h>
#include <string.h>

typedef gint (*LfDumpCommandFunc)(const LfDumpOptions *opts, const gchar *path);

typedef struct {
	const gchar       *name;
	const gchar       *usage;
	LfDumpCommandFunc  run;
} LfDumpCommand;

#define LF_DUMP_COMMAND_ENTRY(name, usage) { #name, usage, lf_dump_cmd_##name },

/*
 * command_matches:
 * Table names are C identifiers; the command line spells their
 * underscores as dashes ("mw-nif" runs mw_nif).
 */
static gboolean
command_matches(
	const gchar *typed,
	const gchar *name
){
	for (; *typed != '\0' && *name != '\0'; typed++, name++) {
		if (*typed != *name && !(*typed == '-' && *name == '_'))
			return FALSE;
	}
	return *typed == '\0' && *name == '\0';
}

/* the name as typed on the command line (transfer full) */
static gchar *
command_display(const gchar *name)
{
	return g_strdelimit(g_strdup(name), "_", '-');
}

static const LfDumpCommand commands[] = {
	LF_DUMP_COMMANDS(LF_DUMP_COMMAND_ENTRY)
	{ NULL, NULL, NULL }
};

static gint      opt_record = -1;
static gint      opt_frame = -1;
static gchar    *opt_out = NULL;
static gchar    *opt_palette = NULL;
static gboolean  opt_stats = FALSE;
static gboolean  opt_text = FALSE;
static gchar    *opt_source = NULL;
static gchar    *opt_dfu_path = NULL;
static gchar    *opt_location = NULL;
static gchar    *opt_name = NULL;
static gchar    *opt_type = NULL;
static gchar    *opt_format = NULL;
static gboolean  opt_version = FALSE;
static gboolean  opt_license = FALSE;

static GOptionEntry entries[] = {
	{ "record", 'r', 0, G_OPTION_ARG_INT, &opt_record,
	  "Only this record (texture record, model id or song index)", "N" },
	{ "frame", 'f', 0, G_OPTION_ARG_INT, &opt_frame,
	  "Only this frame (textures, VID, FLC)", "N" },
	{ "out", 'o', 0, G_OPTION_ARG_FILENAME, &opt_out,
	  "Export to this directory (PNG frames, OBJ models, WAV audio, MIDI songs)", "DIR" },
	{ "palette", 'p', 0, G_OPTION_ARG_FILENAME, &opt_palette,
	  "Palette for texture export (default: ART_PAL.COL beside the file)", "FILE" },
	{ "stats", 's', 0, G_OPTION_ARG_NONE, &opt_stats,
	  "qbn: treat the path as a directory and report decoding statistics", NULL },
	{ "text", 't', 0, G_OPTION_ARG_NONE, &opt_text,
	  "qbn: also print the quest's QRC messages", NULL },
	{ "source", 0, 0, G_OPTION_ARG_STRING, &opt_source,
	  "quest: qbn (default), dfu or qbn+dfu-override", "MODE" },
	{ "dfu-path", 0, 0, G_OPTION_ARG_FILENAME, &opt_dfu_path,
	  "quest: a Daggerfall Unity install for quest text", "PATH" },
	{ "location", 'l', 0, G_OPTION_ARG_STRING, &opt_location,
	  "buildings: the town to list; worlddata: the town or block (NAME.RMB) to dump", "NAME" },
	{ "name", 'n', 0, G_OPTION_ARG_STRING, &opt_name,
	  "mw-*: a file inside a .bsa, or a record id (mw-esm)", "NAME" },
	{ "type", 0, 0, G_OPTION_ARG_STRING, &opt_type,
	  "mw-esm: a record type such as NPC_, ARMO or BODY", "TYPE" },
	{ "format", 0, 0, G_OPTION_ARG_STRING, &opt_format,
	  "worlddata: json (default) or yaml", "FORMAT" },
	{ "version", 'V', 0, G_OPTION_ARG_NONE, &opt_version,
	  "Print version and exit", NULL },
	{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license,
	  "Print license information and exit", NULL },
	{ NULL }
};

static const gchar examples[] =
	"\n"
	"Examples:\n"
	"  lf-dump bsa ARENA2/BLOCKS.BSA\n"
	"  lf-dump texture ARENA2/TEXTURE.210 --out /tmp/tex\n"
	"  lf-dump texture ARENA2/TEXTURE.210 -r 3 -f 0 --out /tmp/tex\n"
	"  lf-dump model ARENA2/ARCH3D.BSA --record 456 --out /tmp/models\n"
	"  lf-dump qbn ARENA2/A0C00Y00.QBN --text\n"
	"  lf-dump qbn --stats ARENA2\n"
	"  lf-dump qrc ARENA2/A0C00Y00.QRC\n"
	"  lf-dump class ARENA2\n"
	"  lf-dump monster ARENA2/MONSTER.BSA --record 0\n"
	"  lf-dump items DAGGER/FALL.EXE --record 113\n"
	"  lf-dump snd ARENA2/DAGGER.SND --record 309 --out /tmp/snd\n"
	"  lf-dump biog ARENA2/BIOG00T0.TXT --record 0\n"
	"  lf-dump faction ARENA2/FACTION.TXT --record 1\n"
	"  lf-dump book ARENA2/BOOKS/BOK00000.TXT --record 0\n"
	"  lf-dump spells ARENA2/SPELLS.STD\n"
	"  lf-dump vid ARENA2/ANIM0000.VID --frame 10 --out /tmp/vid\n"
	"  lf-dump flc ARENA2/AZURA.FLC --out /tmp/flc\n"
	"  lf-dump midi ARENA2/MIDI.BSA --record 3 --out /tmp/music\n"
	"  lf-dump quest ARENA2/_BRISIEN.QBN\n"
	"  lf-dump quest _TUTOR__ --source dfu --dfu-path ~/games/DaggerfallUnity\n"
	"  lf-dump buildings ARENA2 --location Daggerfall\n"
	"  lf-dump mainquest ARENA2\n"
	"  lf-dump save ~/.local/share/librefall/saves/quicksave.yaml\n"
	"  lf-dump mw-bsa 'Data Files/Morrowind.bsa' --stats\n"
	"  lf-dump mw-esm 'Data Files/Morrowind.esm' --type RACE\n"
	"  lf-dump mw-nif 'Data Files/Morrowind.bsa' --name meshes/r/xguar.nif --out /tmp/guar\n"
	"  lf-dump mw-nif 'Data Files/Morrowind.bsa' --stats\n"
	"  lf-dump mw-kf 'Data Files/Morrowind.bsa' --name meshes/xbase_anim.kf\n"
	"  lf-dump mw-dds 'Data Files/Morrowind.bsa' --name textures/tx_wood.dds --out /tmp/tex\n"
	"  lf-dump worlddata ARENA2 --location Daggerfall --out WorldData\n"
	"  lf-dump worlddata ARENA2 --location TVRNAS01.RMB --record 0 --format yaml\n"
	"  lf-dump roads ARENA2 --location \"Daggerfall>Wayrest\" --out maps\n"
	"  lf-dump worlddata --stats ~/.local/share/librefall/WorldData\n"
	"  lf-dump navmesh ARENA2 --location \"Privateer's Hold\" --stats --out /tmp/nav\n";

static const gchar license_text[] =
	"lf-dump - part of librefall\n"
	"Copyright (C) 2026 Zach Podbielniak\n"
	"License AGPLv3+: GNU AGPL version 3 or later <https://www.gnu.org/licenses/agpl.html>\n"
	"This is free software: you are free to change and redistribute it.\n"
	"There is NO WARRANTY, to the extent permitted by law.\n";

/* "Commands:" section of --help, built from the table, then examples */
static gchar *
build_description(void)
{
	GString *text;
	guint i;

	text = g_string_new("Commands:\n");
	for (i = 0; commands[i].name != NULL; i++) {
		g_autofree gchar *label = NULL;

		g_autofree gchar *display = command_display(commands[i].name);

		label = g_strdup_printf("%s FILE", display);
		g_string_append_printf(text, "  %-15s %s\n", label, commands[i].usage);
	}
	g_string_append(text, examples);
	return g_string_free(text, FALSE);
}

/* comma-separated command names, for the unknown command message */
static gchar *
command_names(void)
{
	GString *text;
	guint i;

	text = g_string_new(NULL);
	for (i = 0; commands[i].name != NULL; i++) {
		g_autofree gchar *display = command_display(commands[i].name);

		g_string_append_printf(text, "%s%s", i > 0 ? ", " : "", display);
	}
	return g_string_free(text, FALSE);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *description = NULL;
	LfDumpOptions opts;
	const gchar *command;
	gint status;
	guint i;

	context = g_option_context_new("COMMAND FILE - inspect Daggerfall data files");
	description = build_description();
	g_option_context_set_description(context, description);
	g_option_context_add_main_entries(context, entries, NULL);
	if (!g_option_context_parse(context, &argc, &argv, &error)) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_USAGE;
	}

	/* raylib logs every file write at INFO; keep the CLI quiet */
	SetTraceLogLevel(LOG_WARNING);

	if (opt_version) {
		g_print("lf-dump %s\n", lf_get_version());
		return LF_DUMP_EXIT_OK;
	}
	if (opt_license) {
		g_print("%s", license_text);
		return LF_DUMP_EXIT_OK;
	}

	if (argc != 3) {
		g_autofree gchar *help = NULL;

		help = g_option_context_get_help(context, TRUE, NULL);
		g_printerr("%s", help);
		return LF_DUMP_EXIT_USAGE;
	}

	opts.record = opt_record;
	opts.frame = opt_frame;
	opts.out = opt_out;
	opts.palette = opt_palette;
	opts.stats = opt_stats;
	opts.text = opt_text;
	opts.source = opt_source;
	opts.dfu_path = opt_dfu_path;
	opts.location = opt_location;
	opts.name = opt_name;
	opts.type = opt_type;
	opts.format = opt_format;

	command = argv[1];
	status = LF_DUMP_EXIT_USAGE;
	for (i = 0; commands[i].name != NULL; i++) {
		if (command_matches(command, commands[i].name))
			break;
	}
	if (commands[i].name != NULL) {
		status = commands[i].run(&opts, argv[2]);
	} else {
		g_autofree gchar *names = NULL;

		names = command_names();
		g_printerr("lf-dump: unknown command '%s' (%s)\n", command, names);
	}

	g_free(opt_out);
	g_free(opt_palette);
	g_free(opt_source);
	g_free(opt_dfu_path);
	g_free(opt_location);
	g_free(opt_name);
	g_free(opt_type);
	g_free(opt_format);
	return status;
}
