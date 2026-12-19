/*
 * lf-macro-python.c - /run code in Python, preempted by the frame budget
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps unit G7 (U8.3).  Lua code of a macro is a coroutine the scheduler
 * suspends when the frame's budget is spent; Python has no coroutine
 * for a plain script, so the script runs in a thread of its own that
 * the macro runner hands to one frame at a time: a harness (below,
 * loaded once into the context) starts the code in a worker thread with
 * a trace function that blocks the worker when the deadline of the
 * resume has passed, and every frame the task's step wakes the worker
 * and waits until it blocks again or ends.  Exactly one of the game and
 * the script runs at any time (the step waits), so the script uses the
 * lf.* API as a coroutine would; a loop that never returns costs one
 * budget per frame instead of the frame.  The interpreter is the one
 * libregnum embeds (Python and PyGObject share it); the main thread
 * keeps the GIL except while it waits.
 *
 * Gjs (SpiderMonkey exposes no interrupt) and crispy C (native code)
 * cannot be suspended: they still run to the end at once.
 */

#include "librefall.h"
#include "macro/lf-macro-python-private.h"

#include <libregnum.h>
#include <string.h>

/* object data on the context once the harness is in */
#define HARNESS_KEY "lf-macro-harness"

/*
 * The harness: plain Python 3, no dependencies beyond the standard
 * library.  One exception is formatted as it loads: the first formatting
 * runs far more code on Python 3.15, and under a task's trace that
 * took a failing macro some fifty frames to end instead of one or two.
 */
static const gchar harness_source[] =
"import sys, threading, time, traceback\n"
"try:\n"
"    raise ValueError('warm-up')\n"
"except ValueError as exc:\n"
"    traceback.format_exception_only(type(exc), exc)\n"
"\n"
"class _LfMacroTask(object):\n"
"    def __init__(self, source, name):\n"
"        self.source = source\n"
"        self.name = name\n"
"        self.go = threading.Event()\n"
"        self.paused = threading.Event()\n"
"        self.deadline = 0.0\n"
"        self.finished = False\n"
"        self.error = ''\n"
"        self.cancelled = False\n"
"        self.ticks = 0\n"
"        self.thread = threading.Thread(target=self._main, daemon=True)\n"
"        self.thread.start()\n"
"\n"
"    def _trace(self, frame, event, arg):\n"
"        self.ticks += 1\n"
"        if self.cancelled:\n"
"            raise SystemExit()\n"
"        if self.ticks % 100 == 0 and time.monotonic() >= self.deadline:\n"
"            self.go.clear()\n"
"            self.paused.set()\n"
"            self.go.wait()\n"
"            if self.cancelled:\n"
"                raise SystemExit()\n"
"        return self._trace\n"
"\n"
"    def _main(self):\n"
"        self.go.wait()\n"
"        try:\n"
"            if not self.cancelled:\n"
"                code = compile(self.source, self.name, 'exec')\n"
"                sys.settrace(self._trace)\n"
"                exec(code, globals())\n"
"        except SystemExit:\n"
"            pass\n"
"        except BaseException as exc:\n"
"            self.error = ''.join(traceback.format_exception_only(type(exc), exc)).strip()\n"
"        finally:\n"
"            sys.settrace(None)\n"
"            self.finished = True\n"
"            self.paused.set()\n"
"\n"
"_lf_macro_tasks = {}\n"
"\n"
"def _lf_macro_start(task_id, source, name):\n"
"    _lf_macro_tasks[task_id] = _LfMacroTask(source, name)\n"
"    return 'started'\n"
"\n"
"def _lf_macro_step(task_id, budget):\n"
"    task = _lf_macro_tasks.get(task_id)\n"
"    if task is None:\n"
"        return 'done'\n"
"    task.deadline = time.monotonic() + budget\n"
"    task.paused.clear()\n"
"    task.go.set()\n"
"    task.paused.wait()\n"
"    if not task.finished:\n"
"        return 'running'\n"
"    del _lf_macro_tasks[task_id]\n"
"    if task.error:\n"
"        return 'error:' + task.error\n"
"    return 'done'\n"
"\n"
"def _lf_macro_cancel(task_id):\n"
"    task = _lf_macro_tasks.pop(task_id, None)\n"
"    if task is None:\n"
"        return 'done'\n"
"    task.cancelled = True\n"
"    task.go.set()\n"
"    task.paused.wait(2.0)\n"
"    return 'done'\n";

/* what a task keeps */
typedef struct {
	GWeakRef            context;     /* the Python context */
	GWeakRef            scheduler;   /* the runner's scheduler (the budget) */
	gint64              id;
	gboolean            ended;
} PyRun;

static void
py_run_free(gpointer data)
{
	PyRun *run;

	run = (PyRun *)data;
	g_weak_ref_clear(&run->context);
	g_weak_ref_clear(&run->scheduler);
	g_free(run);
}

gboolean
lf_macro_python_is_runtime(LrgScripting *context)
{
#ifdef LRG_HAS_PYTHON
	if (context == NULL)
		return FALSE;
	if (LRG_IS_SCRIPTING_PYTHON(context))
		return TRUE;
#ifdef LRG_HAS_GI
	if (LRG_IS_SCRIPTING_PYGOBJECT(context))
		return TRUE;
#endif
#endif
	(void)context;
	return FALSE;
}

/* calls a harness function with (id[, source, name | budget]); its text answer, NULL on error */
static gchar *
call_harness(
	LrgScripting *context,
	const gchar  *func,
	gint64        id,
	const gchar  *source,
	const gchar  *name,
	gdouble       budget,
	GError      **error
){
	GValue args[3] = { G_VALUE_INIT, G_VALUE_INIT, G_VALUE_INIT };
	GValue result = G_VALUE_INIT;
	gchar *text;
	guint n;

	g_value_init(&args[0], G_TYPE_INT64);
	g_value_set_int64(&args[0], id);
	n = 1;
	if (source != NULL) {
		g_value_init(&args[1], G_TYPE_STRING);
		g_value_set_string(&args[1], source);
		g_value_init(&args[2], G_TYPE_STRING);
		g_value_set_string(&args[2], name);
		n = 3;
	} else if (budget > 0.0) {
		g_value_init(&args[1], G_TYPE_DOUBLE);
		g_value_set_double(&args[1], budget);
		n = 2;
	}
	text = NULL;
	if (lrg_scripting_call_function(context, func, &result, n, args, error) && G_VALUE_HOLDS_STRING(&result))
		text = g_value_dup_string(&result);
	else if (error != NULL && *error == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s gave no answer", func);
	if (G_IS_VALUE(&result))
		g_value_unset(&result);
	g_value_unset(&args[0]);
	if (G_IS_VALUE(&args[1]))
		g_value_unset(&args[1]);
	if (G_IS_VALUE(&args[2]))
		g_value_unset(&args[2]);
	return text;
}

/* one resume: the worker runs up to the frame's budget (a share of it), or ends */
static gboolean
py_step(
	LrgScriptTask  *task,
	gpointer        user_data,
	GError        **error
){
	g_autoptr(LrgScripting) context = NULL;
	g_autoptr(LrgScriptScheduler) scheduler = NULL;
	g_autofree gchar *answer = NULL;
	PyRun *run;
	gdouble budget;

	run = (PyRun *)user_data;
	context = (LrgScripting *)g_weak_ref_get(&run->context);
	if (context == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_FAILED, "the Python context is gone");
		return FALSE;
	}
	if (lrg_script_task_is_cancel_requested(task)) {
		/* the worker is woken and told to leave */
		g_free(call_harness(context, "_lf_macro_cancel", run->id, NULL, NULL, 0.0, NULL));
		run->ended = TRUE;
		lrg_script_task_finish(task);
		return TRUE;
	}
	scheduler = (LrgScriptScheduler *)g_weak_ref_get(&run->scheduler);
	budget = scheduler != NULL ? (gdouble)lrg_script_scheduler_get_frame_budget_us(scheduler) / 1.0e6 : 0.002;
	/* tasks share the frame: this one gets most of it, the others what is left */
	budget = MAX(budget * 0.75, 0.0005);
	answer = call_harness(context, "_lf_macro_step", run->id, NULL, NULL, budget, error);
	if (answer == NULL)
		return FALSE;
	if (strcmp(answer, "running") == 0)
		return TRUE;
	run->ended = TRUE;
	if (g_str_has_prefix(answer, "error:")) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", answer + 6);
		return FALSE;
	}
	lrg_script_task_finish(task);
	return TRUE;
}

LrgScriptTask *
lf_macro_python_task_new(
	LrgScripting       *context,
	LrgScriptScheduler *scheduler,
	gint64              id,
	const gchar        *chunk,
	const gchar        *code,
	GError            **error
){
	g_autofree gchar *started = NULL;
	PyRun *run;

	g_return_val_if_fail(LRG_IS_SCRIPTING(context), NULL);
	g_return_val_if_fail(code != NULL, NULL);

	/* the harness, once per context */
	if (g_object_get_data(G_OBJECT(context), HARNESS_KEY) == NULL) {
		if (!lrg_scripting_load_string(context, "lf-macro-harness", harness_source, error))
			return NULL;
		g_object_set_data(G_OBJECT(context), HARNESS_KEY, GINT_TO_POINTER(1));
	}

	started = call_harness(context, "_lf_macro_start", id, code, chunk, 0.0, error);
	if (started == NULL)
		return NULL;
	run = g_new0(PyRun, 1);
	g_weak_ref_init(&run->context, context);
	g_weak_ref_init(&run->scheduler, scheduler);
	run->id = id;
	return lrg_script_task_callback_new(py_step, run, py_run_free);
}
