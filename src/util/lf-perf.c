/*
 * lf-perf.c - frame timing breakdown (LIBREFALL_PERF_LOG)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * CPU stage times come from the monotonic clock.  GPU stage times come
 * from GL timestamp queries (glQueryCounter, GL 3.3 / ARB_timer_query)
 * looked up at run time with dlsym, so the library gains no GL link of
 * its own and a driver without them only loses the GPU columns.  Each
 * frame's queries live in one of PERF_FRAMES_IN_FLIGHT slots and are
 * read back when the slot comes round again, by which time the GPU has
 * finished them.
 */

#include "util/lf-perf-private.h"
#include "util/lf-fs.h"

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <raylib.h>
#include <rlgl.h>

/* frames between written lines, unless LIBREFALL_PERF_INTERVAL says */
#define PERF_DEFAULT_INTERVAL (120u)

/* query slots: a frame's queries are read this many frames later */
#define PERF_FRAMES_IN_FLIGHT (4u)

/* GPU marks per frame (begin and end each take one) */
#define PERF_MAX_MARKS (1024u)

/* GL_TIMESTAMP, GL_QUERY_RESULT */
#define PERF_GL_TIMESTAMP    (0x8E28u)
#define PERF_GL_QUERY_RESULT (0x8866u)

typedef void (*GenQueriesFunc)(gint n, guint *ids);
typedef void (*QueryCounterFunc)(guint id, guint target);
typedef void (*GetQueryObjectui64vFunc)(guint id, guint pname, guint64 *value);
typedef void (*FlushFunc)(void);
typedef void (*SwapIntervalFunc)(gint interval);

/* one GPU mark: a stage's begin or end */
typedef struct {
	guint8   stage;
	gboolean begin;
} Mark;

/* the queries of one frame in flight */
typedef struct {
	guint    queries[PERF_MAX_MARKS];
	Mark     marks[PERF_MAX_MARKS];
	guint    n_marks;
	gboolean pending;
} FrameSlot;

typedef struct {
	gboolean initialised;
	gboolean enabled;
	FILE    *out;
	guint    interval;

	/* the open stage starts (ns), the per-interval sums */
	gint64   started[LF_PERF_N_STAGES];
	gdouble  cpu_ms[LF_PERF_N_STAGES];
	gdouble  frame_cpu_ms[LF_PERF_N_STAGES];  /* this frame only */
	gdouble  spike_ms;
	gdouble  gpu_ms[LF_PERF_N_STAGES];
	guint    gpu_frames;
	guint64  counts[LF_PERF_N_COUNTERS];

	/* frames */
	gboolean uncap;      /* LIBREFALL_PERF_UNCAPPED: no frame cap, no vsync */
	gboolean uncapped;   /* done (needs the window, so at the first frame) */
	gint64   last_mark;
	guint    frames;
	gdouble  frame_ms_sum;
	gdouble  frame_ms_min;
	gdouble  frame_ms_max;
	guint64  total_frames;

	/* GPU queries */
	gboolean gpu;
	GenQueriesFunc gen_queries;
	QueryCounterFunc query_counter;
	GetQueryObjectui64vFunc get_query_ui64;
	FlushFunc flush;
	FrameSlot *slots;
	guint      slot;
} Perf;

static Perf perf;

/* debug.perf-log (lf_perf_set_log()); the environment wins */
static gchar *configured_log;

static const gchar *const stage_names[LF_PERF_N_STAGES] = {
	"update", "stream", "light", "sky", "terrain", "models", "flats", "actors", "ui", "upload",
	"shadows", "look", "mw", "fx"
};

static const gchar *const counter_names[LF_PERF_N_COUNTERS] = {
	"flats", "flat-batches", "scenes", "scenes-culled", "chunks", "particles"
};

/* the monotonic clock in nanoseconds */
static gint64
now_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (gint64)ts.tv_sec * G_GINT64_CONSTANT(1000000000) + (gint64)ts.tv_nsec;
}

/*
 * perf_init:
 * Reads the environment once.  An unwritable log file falls back to
 * stderr with a warning rather than silently measuring nothing.
 */
static void
perf_init(void)
{
	const gchar *target;
	const gchar *interval;

	perf.initialised = TRUE;
	target = g_getenv("LIBREFALL_PERF_LOG");
	if (target == NULL || *target == '\0')
		target = configured_log;
	if (target == NULL || *target == '\0')
		return;

	perf.enabled = TRUE;
	perf.out = stderr;
	if (g_strcmp0(target, "1") != 0 && g_strcmp0(target, "stderr") != 0 &&
	    g_strcmp0(target, "-") != 0) {
		perf.out = fopen(target, "a");
		if (perf.out == NULL) {
			g_warning("perf: cannot open %s; logging to stderr", target);
			perf.out = stderr;
		}
	}
	perf.interval = PERF_DEFAULT_INTERVAL;
	interval = g_getenv("LIBREFALL_PERF_INTERVAL");
	if (interval != NULL && g_ascii_strtoull(interval, NULL, 10) > 0)
		perf.interval = (guint)g_ascii_strtoull(interval, NULL, 10);
	perf.frame_ms_min = G_MAXDOUBLE;
	perf.spike_ms = 50.0;
	if (g_getenv("LIBREFALL_PERF_SPIKE_MS") != NULL &&
	    g_ascii_strtod(g_getenv("LIBREFALL_PERF_SPIKE_MS"), NULL) > 0.0)
		perf.spike_ms = g_ascii_strtod(g_getenv("LIBREFALL_PERF_SPIKE_MS"), NULL);

	perf.uncap = g_strcmp0(g_getenv("LIBREFALL_PERF_UNCAPPED"), "1") == 0;

	/* GPU timestamps unless LIBREFALL_PERF_GPU=0 */
	if (g_strcmp0(g_getenv("LIBREFALL_PERF_GPU"), "0") != 0) {
		perf.gen_queries = (GenQueriesFunc)dlsym(RTLD_DEFAULT, "glGenQueries");
		perf.query_counter = (QueryCounterFunc)dlsym(RTLD_DEFAULT, "glQueryCounter");
		perf.get_query_ui64 = (GetQueryObjectui64vFunc)dlsym(RTLD_DEFAULT, "glGetQueryObjectui64v");
		perf.flush = (FlushFunc)dlsym(RTLD_DEFAULT, "glFlush");
		perf.gpu = perf.gen_queries != NULL && perf.query_counter != NULL &&
		           perf.get_query_ui64 != NULL && perf.flush != NULL;
	}
}

/*
 * lf_perf_set_log:
 * Only before the first measurement: perf_init() reads the target once.
 */
void
lf_perf_set_log(const gchar *target)
{
	g_autofree gchar *expanded = NULL;

	if (perf.initialised) {
		g_debug("perf: the log target is read at the first frame; %s ignored",
		        target != NULL ? target : "(null)");
		return;
	}
	/* "1", "-" and "stderr" stay special; a leading ~/ is the home directory */
	expanded = lf_fs_expand_user_path(target);
	g_free(configured_log);
	configured_log = (gchar *)g_steal_pointer(&expanded);
}

gboolean
lf_perf_enabled(void)
{
	if (!perf.initialised)
		perf_init();
	return perf.enabled;
}

/*
 * gpu_mark:
 * Records a timestamp query for a stage boundary.  The query objects
 * are created on first use, when the GL context certainly exists.
 */
static void
gpu_mark(
	LfPerfStage stage,
	gboolean    begin
){
	FrameSlot *slot;

	if (!perf.gpu)
		return;
	if (perf.slots == NULL) {
		guint i;

		perf.slots = g_new0(FrameSlot, PERF_FRAMES_IN_FLIGHT);
		for (i = 0; i < PERF_FRAMES_IN_FLIGHT; i++)
			perf.gen_queries((gint)PERF_MAX_MARKS, perf.slots[i].queries);
	}
	slot = &perf.slots[perf.slot];
	if (slot->n_marks >= PERF_MAX_MARKS)
		return;

	/* rlgl batches immediate-mode vertices: send them now so they are
	 * timed in the stage that issued them */
	rlDrawRenderBatchActive();
	perf.query_counter(slot->queries[slot->n_marks], PERF_GL_TIMESTAMP);
	/* submit now: a timestamp waiting in the driver's command buffer
	 * would count the CPU time until the next flush as GPU time */
	perf.flush();
	slot->marks[slot->n_marks].stage = (guint8)stage;
	slot->marks[slot->n_marks].begin = begin;
	slot->n_marks++;
	slot->pending = TRUE;
}

/*
 * gpu_collect:
 * Reads back the queries of the slot about to be reused and adds each
 * begin/end pair's span to its stage.
 */
static void
gpu_collect(FrameSlot *slot)
{
	guint64 begun[LF_PERF_N_STAGES];
	guint i;

	if (!slot->pending)
		return;
	memset(begun, 0, sizeof(begun));
	for (i = 0; i < slot->n_marks; i++) {
		guint64 t;
		guint stage;

		t = 0;
		perf.get_query_ui64(slot->queries[i], PERF_GL_QUERY_RESULT, &t);
		stage = slot->marks[i].stage;
		if (slot->marks[i].begin)
			begun[stage] = t;
		else if (begun[stage] != 0 && t >= begun[stage])
			perf.gpu_ms[stage] += (gdouble)(t - begun[stage]) / 1.0e6;
	}
	perf.gpu_frames++;
	slot->n_marks = 0;
	slot->pending = FALSE;
}

void
lf_perf_begin(LfPerfStage stage)
{
	if (!lf_perf_enabled() || stage >= LF_PERF_N_STAGES)
		return;
	gpu_mark(stage, TRUE);
	perf.started[stage] = now_ns();
}

void
lf_perf_end(LfPerfStage stage)
{
	if (!lf_perf_enabled() || stage >= LF_PERF_N_STAGES || perf.started[stage] == 0)
		return;
	{
		gdouble ms;

		ms = (gdouble)(now_ns() - perf.started[stage]) / 1.0e6;
		perf.cpu_ms[stage] += ms;
		perf.frame_cpu_ms[stage] += ms;
	}
	perf.started[stage] = 0;
	gpu_mark(stage, FALSE);
}

void
lf_perf_count(
	LfPerfCounter counter,
	guint         n
){
	if (!lf_perf_enabled() || counter >= LF_PERF_N_COUNTERS)
		return;
	perf.counts[counter] += n;
}

/*
 * write_line:
 * One line of interval averages: frame rate and time (mean, min,
 * max), the CPU and GPU milliseconds of each stage, and the counters.
 */
static void
write_line(void)
{
	GString *line;
	gdouble n;
	guint i;

	n = (gdouble)perf.frames;
	line = g_string_new(NULL);
	g_string_append_printf(line, "perf: frame %" G_GUINT64_FORMAT " fps %.1f frame-ms %.2f min %.2f max %.2f | cpu",
	                       perf.total_frames, 1000.0 / (perf.frame_ms_sum / n),
	                       perf.frame_ms_sum / n, perf.frame_ms_min, perf.frame_ms_max);
	for (i = 0; i < LF_PERF_N_STAGES; i++)
		g_string_append_printf(line, " %s %.2f", stage_names[i], perf.cpu_ms[i] / n);
	if (perf.gpu && perf.gpu_frames > 0) {
		g_string_append(line, " | gpu");
		for (i = 0; i < LF_PERF_N_STAGES; i++)
			g_string_append_printf(line, " %s %.2f", stage_names[i],
			                       perf.gpu_ms[i] / (gdouble)perf.gpu_frames);
	}
	g_string_append(line, " |");
	for (i = 0; i < LF_PERF_N_COUNTERS; i++)
		g_string_append_printf(line, " %s %.0f", counter_names[i], (gdouble)perf.counts[i] / n);
	g_string_append_c(line, '\n');
	fputs(line->str, perf.out);
	fflush(perf.out);
	g_string_free(line, TRUE);
}

/*
 * uncap:
 * LIBREFALL_PERF_UNCAPPED=1 measures the headroom: raylib's frame cap
 * off (SetTargetFPS(0)) and the swap interval 0 (glfwSwapInterval,
 * looked up at run time; GLFW applies it to the current context).  The
 * game's own video.vsync / video.target-fps are left alone otherwise.
 */
static void
uncap(void)
{
	SwapIntervalFunc swap_interval;

	perf.uncapped = TRUE;
	SetTargetFPS(0);
	swap_interval = (SwapIntervalFunc)dlsym(RTLD_DEFAULT, "glfwSwapInterval");
	if (swap_interval != NULL)
		swap_interval(0);
	else
		g_warning("perf: no glfwSwapInterval; vsync stays as configured");
}

void
lf_perf_frame_mark(void)
{
	gint64 t;

	if (!lf_perf_enabled())
		return;
	if (perf.uncap && !perf.uncapped)
		uncap();

	/* the GPU slot of the frame that ends here moves on; the next one
	 * is collected before it is reused */
	if (perf.slots != NULL) {
		perf.slot = (perf.slot + 1) % PERF_FRAMES_IN_FLIGHT;
		gpu_collect(&perf.slots[perf.slot]);
	}

	t = now_ns();
	if (perf.last_mark != 0) {
		gdouble ms;

		ms = (gdouble)(t - perf.last_mark) / 1.0e6;
		if (ms > perf.spike_ms) {
			GString *line;
			guint i;

			line = g_string_new(NULL);
			g_string_append_printf(line, "perf: spike frame %" G_GUINT64_FORMAT " ms %.2f | cpu",
			                       perf.total_frames + 1, ms);
			for (i = 0; i < LF_PERF_N_STAGES; i++)
				g_string_append_printf(line, " %s %.2f", stage_names[i], perf.frame_cpu_ms[i]);
			g_string_append_c(line, '\n');
			fputs(line->str, perf.out);
			g_string_free(line, TRUE);
		}
		perf.frame_ms_sum += ms;
		perf.frame_ms_min = MIN(perf.frame_ms_min, ms);
		perf.frame_ms_max = MAX(perf.frame_ms_max, ms);
		perf.frames++;
		perf.total_frames++;
	}
	perf.last_mark = t;
	memset(perf.frame_cpu_ms, 0, sizeof(perf.frame_cpu_ms));

	if (perf.frames >= perf.interval) {
		write_line();
		memset(perf.cpu_ms, 0, sizeof(perf.cpu_ms));
		memset(perf.gpu_ms, 0, sizeof(perf.gpu_ms));
		memset(perf.counts, 0, sizeof(perf.counts));
		perf.gpu_frames = 0;
		perf.frames = 0;
		perf.frame_ms_sum = 0.0;
		perf.frame_ms_min = G_MAXDOUBLE;
		perf.frame_ms_max = 0.0;
	}
}
