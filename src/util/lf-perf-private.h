/*
 * lf-perf-private.h - frame timing breakdown (LIBREFALL_PERF_LOG)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A debugging aid for the renderer: with LIBREFALL_PERF_LOG set, every
 * frame's CPU time is split into stages (update, streaming, lighting,
 * sky, terrain, models, flats, actors, UI) and, when the GL driver has
 * timer queries, the GPU time of the same stages is measured with
 * timestamp queries read back a few frames later.  Every
 * LIBREFALL_PERF_INTERVAL frames (default 120) one line of averages
 * goes to the file LIBREFALL_PERF_LOG (or `debug.perf-log`, `--perf-log`)
 * names, or to stderr for "1", "-" or "stderr".  A frame longer than LIBREFALL_PERF_SPIKE_MS (default 50)
 * also gets a line of its own with its stage times ("perf: spike"), so
 * streaming hitches can be told apart.  LIBREFALL_PERF_UNCAPPED=1 turns
 * the frame cap and vsync off to show the headroom, LIBREFALL_PERF_GPU=0
 * the GPU timestamps (and their flushes).  Without LIBREFALL_PERF_LOG
 * every call is a single branch.
 *
 * See docs/world/performance.org.
 */

#ifndef LF_PERF_PRIVATE_H
#define LF_PERF_PRIVATE_H

#include <glib.h>

G_BEGIN_DECLS

/*
 * LfPerfStage:
 * The measured stages.  Stages must not nest in each other except
 * LF_PERF_STREAM inside LF_PERF_UPDATE (its time is part of both).
 */
typedef enum {
	LF_PERF_UPDATE = 0,  /* the window's pre_update: input, session step, rig */
	LF_PERF_STREAM,      /* overworld streaming: plan, pixel loads */
	LF_PERF_LIGHTING,    /* light selection, grid build and upload */
	LF_PERF_SKY,         /* sky dome or painted sky */
	LF_PERF_TERRAIN,     /* terrain chunks */
	LF_PERF_MODELS,      /* static model batches and scene objects */
	LF_PERF_FLATS,       /* billboard batches */
	LF_PERF_ACTORS,      /* enemies, loot, NPCs, missiles */
	LF_PERF_UI,          /* weapon, hands, weather overlay, frames, HUD */
	LF_PERF_UPLOAD,      /* GPU uploads of newly streamed map pixels */
	LF_PERF_SHADOWS,     /* M14: the shadow passes (their draws count here too) */
	LF_PERF_WORLD_LOOK,  /* M14 (U14.3): horizon ring, trees, grass, shaded water */
	LF_PERF_MW,          /* M14 (U14.4): the Morrowind bodies, arms and their poses */
	LF_PERF_PARTICLES,   /* pack gaps: mod prefabs' particle systems (step and draw) */
	LF_PERF_N_STAGES
} LfPerfStage;

/*
 * LfPerfCounter:
 * Per-frame counts reported as averages.
 */
typedef enum {
	LF_PERF_COUNT_FLATS = 0,     /* billboards submitted for drawing */
	LF_PERF_COUNT_FLAT_BATCHES,  /* billboard batch draws */
	LF_PERF_COUNT_SCENES,        /* pixel scenes drawn */
	LF_PERF_COUNT_SCENES_CULLED, /* pixel scenes skipped by culling */
	LF_PERF_COUNT_CHUNKS,        /* terrain chunks drawn */
	LF_PERF_COUNT_PARTICLES,     /* pack gaps: prefab particles alive in the drawn scenes */
	LF_PERF_N_COUNTERS
} LfPerfCounter;

/*
 * lf_perf_set_log:
 * @target: (nullable): `debug.perf-log`: a file, "-" or "stderr" for
 *   standard error, NULL for none
 * The log target when LIBREFALL_PERF_LOG is not set (the environment
 * wins, so scripts keep working).  Must run before the first
 * lf_perf_enabled() / frame mark (lf_game_run() calls it); later calls
 * are ignored.
 */
void
lf_perf_set_log(const gchar *target);

/*
 * lf_perf_enabled:
 * Whether LIBREFALL_PERF_LOG is set (read once).
 */
gboolean
lf_perf_enabled(void);

/*
 * lf_perf_frame_mark:
 * Ends the previous frame and starts the next; call once per frame at
 * the same point (the window's pre_update).  Writes the averages every
 * interval.
 */
void
lf_perf_frame_mark(void);

/*
 * lf_perf_begin:
 * @stage: the stage starting now
 *
 * Starts timing @stage (CPU, and GPU with a timestamp query; the GPU
 * mark flushes rlgl's pending batch first so the work lands in the
 * right stage).  Calls may repeat in a frame; times accumulate.
 */
void
lf_perf_begin(LfPerfStage stage);

/*
 * lf_perf_end:
 * @stage: the stage ending now
 *
 * Stops timing @stage.
 */
void
lf_perf_end(LfPerfStage stage);

/*
 * lf_perf_count:
 * @counter: what to count
 * @n: how many to add this frame
 */
void
lf_perf_count(
	LfPerfCounter counter,
	guint         n
);

G_END_DECLS

#endif /* LF_PERF_PRIVATE_H */
