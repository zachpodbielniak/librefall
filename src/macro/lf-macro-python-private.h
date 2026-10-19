/*
 * lf-macro-python-private.h - /run code in Python as a budgeted task
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef LF_MACRO_PYTHON_PRIVATE_H
#define LF_MACRO_PYTHON_PRIVATE_H

#include <glib-object.h>
#include <libregnum.h>

G_BEGIN_DECLS

/* whether @context is the embedded Python (plain or PyGObject) */
G_GNUC_INTERNAL gboolean
lf_macro_python_is_runtime(LrgScripting *context);

/*
 * A task (a callback task of @scheduler) that runs @code in Python in a
 * thread the task hands one budget of the frame at a time; the task ends
 * when the code does, fails with its exception, and stops the code when
 * cancelled.  @id tells this run's harness state apart.  NULL with @error
 * when the harness or the start failed.
 */
G_GNUC_INTERNAL LrgScriptTask *
lf_macro_python_task_new(
	LrgScripting       *context,
	LrgScriptScheduler *scheduler,
	gint64              id,
	const gchar        *chunk,
	const gchar        *code,
	GError            **error
);

G_END_DECLS

#endif
