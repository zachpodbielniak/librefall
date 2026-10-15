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
 * subcommand (qbn in M7, cfg/monster in M3, ...) is one file plus one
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
} LfDumpOptions;

/*
 * The subcommand table: X(name, usage) where usage is the --help line
 * (without the leading "  name FILE").  Order is the --help order.
 */
#define LF_DUMP_COMMANDS(X) \
	X(bsa, "list the records of a BSA archive") \
	X(texture, "list a TEXTURE.nnn archive; export frames with --out") \
	X(model, "list ARCH3D.BSA models; --record ID details one, --out exports it as Wavefront OBJ") \
	X(vid, "list a VID cinematic's frames; --out exports frames as PNG and the audio as WAV") \
	X(flc, "list an FLC animation; --out exports its frames as PNG") \
	X(midi, "list MIDI.BSA (or one .HMI) songs; --record N details one, --out writes .mid files")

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

G_END_DECLS

#endif /* LF_DUMP_H */
