/*
 * lf-dump.h - lf-dump's subcommand table and shared options
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Private to the lf-dump tool (not part of liblibrefall).  Every
 * subcommand lives in its own tools/lf-dump-<name>.c exporting
 *
 *   gint lf_dump_cmd_<name>(const LfDumpOptions *opts, const gchar *path);
 *
 * and is listed once in LF_DUMP_COMMANDS below with its usage line.
 * The Makefile links every tools/lf-dump-*.c into lf-dump, so a new
 * subcommand (qbn in M7, cfg/monster in M3, quest and buildings in M6,
 * ...) is one file plus one
 * line here.  tools/lf-dump-png.c is the exception: shared helpers
 * declared at the end of this header, not a subcommand.
 */

#ifndef LF_DUMP_H
#define LF_DUMP_H

#include <librefall.h>

G_BEGIN_DECLS

/* exit codes shared by every subcommand */
#define LF_DUMP_EXIT_OK    (0)
#define LF_DUMP_EXIT_USAGE (1)
#define LF_DUMP_EXIT_ERROR (2)

/*
 * LfDumpOptions:
 * The parsed command line options; subcommands read what they need.
 * Strings are owned by lf-dump.c's main().
 */
typedef struct {
	gint         record;   /* -r: only this record / model id, -1 for all */
	gint         frame;    /* -f: only this frame, -1 for all */
	const gchar *out;      /* -o: export directory, NULL for none */
	const gchar *palette;  /* -p: palette file, NULL for ART_PAL.COL */
	gboolean     stats;    /* --stats: summarize a directory (qbn) */
	gboolean     text;     /* --text: also print message text (qbn) */
	const gchar *source;   /* --source: quest source mode (quest), NULL qbn */
	const gchar *dfu_path; /* --dfu-path: Daggerfall Unity install (quest) */
	const gchar *location; /* --location: a town's name (buildings, worlddata), a dungeon (navmesh) */
	const gchar *name;     /* --name: a file inside a .bsa, or a record id (mw-*) */
	const gchar *type;     /* --type: a record type such as NPC_ (mw-esm) */
	const gchar *format;   /* --format: json or yaml (worlddata), NULL json */
} LfDumpOptions;

/*
 * The subcommand table: X(name, usage) where usage is the --help line
 * (without the leading "  name FILE").  Order is the --help order.
 */
#define LF_DUMP_COMMANDS(X) \
	X(bsa, "list the records of a BSA archive") \
	X(texture, "list a TEXTURE.nnn archive; export frames with --out") \
	X(model, "list ARCH3D.BSA models; --record ID details one, --out exports it as Wavefront OBJ") \
	X(qbn, "decode a quest's QBN logic (--text adds QRC messages); --stats DIR checks every QBN/QRC in DIR") \
	X(qrc, "list a quest's QRC messages") \
	X(class, "decode CLASSnn.CFG careers (FILE, or an ARENA2 directory for all classes)") \
	X(monster, "list MONSTER.BSA; --record ID decodes ENEMYnnn.CFG") \
	X(items, "list FALL.EXE item templates with the detected version; --record N details one") \
	X(snd, "list DAGGER.SND clips; --record N --out DIR exports one as WAV") \
	X(biog, "list a BIOG??T0.TXT questionnaire with parsed effects; --record Q one question") \
	X(classes, "list CLASSES.DAT questionnaire tallies and the class each selects") \
	X(namegen, "list NAMEGEN.DAT name part sets; --record B one bank") \
	X(faction, "print the FACTION.TXT tree; --record ID details one faction") \
	X(rumor, "list a save's RUMOR.DAT; --record N prints a rumor's text") \
	X(save, "show a librefall save slot's format, section versions and the conversion a load would apply (U8.1)") \
	X(book, "show a BOOKS/BOK*.TXT header and pages; --record P prints page P") \
	X(spells, "list SPELLS.STD spells; --record N adds its effect slots") \
	X(magic, "list MAGIC.DEF magic item templates") \
	X(vid, "list a VID cinematic's frames; --out exports frames as PNG and the audio as WAV") \
	X(flc, "list an FLC animation; --out exports its frames as PNG") \
	X(midi, "list MIDI.BSA (or one .HMI) songs; --record N details one, --out writes .mid files") \
	X(effects, "list the registered magic effects and map SPELLS.STD (FILE, or an ARENA2 directory) to them; --stats only counts") \
	X(quest, "print a quest's IR and warnings: FILE is a .QBN (ARENA2 beside it) or a quest NAME (ARENA2 from $LIBREFALL_ARENA2); --source qbn|dfu|qbn+dfu-override, --dfu-path PATH") \
	X(buildings, "list a town's buildings (names, types, quality, owners, hours): FILE is an ARENA2 directory, --location NAME the town (M6)") \
	X(mainquest, "list the main quest's story quests of an ARENA2 directory with their videos and the endings' global variables (M7)") \
	X(dfmod, "list a Daggerfall Unity .dfmod bundle's nodes, manifest and assets with their override paths; --record N details one, --out DIR extracts them (M9)") \
	X(mw_bsa, "list a Morrowind .bsa; --name PATH --out DIR extracts one file, --out DIR alone all; --stats counts by type (M9)") \
	X(mw_esm, "show a Morrowind .esm/.esp header and record counts; --type T lists its ids, --type T --name ID dumps one record (M9)") \
	X(mw_nif, "print a Morrowind NIF's block tree and mesh; FILE.bsa --name PATH reads one inside an archive, --stats reads every NIF and KF of the archive, --out DIR exports OBJ, MTL and PNG textures (M9)") \
	X(mw_kf, "list a Morrowind KF's animation groups, text keys and bone tracks (FILE.bsa --name PATH inside an archive) (M9)") \
	X(mw_dds, "show a DDS texture's size, format and mip levels; --out DIR writes it as PNG (--frame N: mip level N; FILE.bsa --name PATH inside an archive) (M9)") \
	X(worlddata, "dump a location (--location NAME or R:I) or a block (--location NAME.RMB, --record N for one building) of an ARENA2 directory as a world-data override (--format json|yaml, --out DIR writes the DFU file name); --stats DIR checks every world-data file in DIR (M9)") \
	X(roads, "summarise the road and track network an ARENA2 directory generates (cached); --location \"FROM>TO\" plans a route, --out DIR writes roads.png (M10)") \
	X(navmesh, "bake a dungeon's navigation mesh (FILE an ARENA2 directory, --location NAME, default Privateer's Hold) and print its statistics; --stats adds the walk grid's, --out DIR writes it as OBJ (M12)")

#define LF_DUMP_DECLARE_COMMAND(name, usage) \
	gint lf_dump_cmd_##name(const LfDumpOptions *opts, const gchar *path);

LF_DUMP_COMMANDS(LF_DUMP_DECLARE_COMMAND)

/* shared helpers (tools/lf-dump-png.c) */

/* writes width x height RGBA8 pixels as a PNG */
gboolean
lf_dump_write_png(
	guint         width,
	guint         height,
	GBytes       *rgba,
	const gchar  *path,
	GError      **error
);

/* creates the --out directory; prints and returns FALSE on failure */
gboolean
lf_dump_prepare_out(const gchar *dir);

/* shared helpers of the mw-* commands (tools/lf-dump-mw-common.c) */

/*
 * the bytes of FILE, or of --name inside FILE when FILE is a .bsa;
 * prints the error and returns NULL on failure.  @out_label gets a name
 * for messages (transfer full).
 */
GBytes *
lf_dump_mw_load(
	const LfDumpOptions  *opts,
	const gchar          *path,
	gchar               **out_label
);

/*
 * the Morrowind data around FILE for texture lookups: FILE itself when
 * it is a .bsa, then the player's install when one is found
 * (LIBREFALL_MORROWIND or autodetection); never NULL
 */
LfMwVfs *
lf_dump_mw_vfs(const gchar *path);

G_END_DECLS

#endif /* LF_DUMP_H */
