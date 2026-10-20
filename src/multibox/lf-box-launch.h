/*
 * lf-box-launch.h - `librefall --multibox N`: the clients, their slots
 *                   and the controller that keeps them lined up
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.3.  The launcher (M16 started N clients side by side in
 * 960 x 540 windows and waited) now chooses a placer and a layout, opens
 * each client at its slot's size and place, and keeps running its
 * #LfBoxController until every client has ended: the windows are placed
 * through the compositor as they open, swapped, focused and lined up on
 * command.  See docs/online/multiboxing.org and
 * docs/control/multibox-layouts.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BOX_LAUNCH_H
#define LF_BOX_LAUNCH_H

#include <glib-object.h>

#include "lf-types.h"
#include "config/lf-config.h"
#include "multibox/lf-box-controller.h"

G_BEGIN_DECLS

/**
 * lf_box_launch_program:
 * @argv0: (nullable): the launcher's argv[0], used when /proc/self/exe
 *   cannot be resolved
 *
 * The librefall binary a box client should exec.  gowl's spawn runs the
 * path in the compositor, where `/proc/self/exe` is the compositor
 * itself (`cmacs --gowl` is emacs).  This returns the path that
 * `/proc/self/exe` names in the launcher, so the client is this
 * executable.
 *
 * Returns: (transfer full): an absolute path when the running binary
 *   can be resolved, otherwise @argv0 or its `PATH` match
 */
gchar *
lf_box_launch_program(const gchar *argv0);

/**
 * lf_box_plan_launch:
 * @count: clients, 2 .. %LF_MULTIBOX_MAX_CLIENTS
 * @base: (nullable): the profiles' prefix and the group, %NULL for "box"
 * @program: the librefall executable
 * @frames: (array length=count): each box's window frame (box 1 first)
 * @extra: (array zero-terminated=1) (nullable): more arguments for every
 *   client, after the launcher's own
 * @error: return location for a #GError
 *
 * The command lines of a launch with a layout: as
 * lf_multibox_plan_launch(), with each client's window at its frame
 * (`multibox.window-x/-y`, `video.width/-height`) and `--set
 * multibox.box=I`, so it connects to the controller.
 *
 * Returns: (transfer full) (element-type GStrv) (nullable): one argument
 *   vector per client; %NULL with %LF_ERROR_INVALID_DATA
 */
GPtrArray *
lf_box_plan_launch(
	guint                count,
	const gchar         *base,
	const gchar         *program,
	const LfBoxRect     *frames,
	const gchar * const *extra,
	GError             **error
);

/**
 * lf_box_controller_new_from_config:
 * @count: the boxes
 * @base: (nullable): the group, %NULL for "box"
 * @config: the multibox.* options (placement, screen, layout, output,
 *   tag, keep-placed, focus-follows-main, main-follows-focus,
 *   round-robin, restore-slots)
 * @error: return location for a #GError
 *
 * The placer of multibox.placement, the built-in layouts and the user's
 * (`multibox-layouts/` in the configuration directory; a bad file is
 * reported and the built-ins stay), the saved seating with
 * multibox.restore-slots, the layout of multibox.layout, and a first
 * line-up (the slots before any window opens).
 *
 * Returns: (transfer full) (nullable): the controller; %NULL with the
 *   errors of lf_box_placer_detect() and lf_box_controller_lineup()
 */
LfBoxController *
lf_box_controller_new_from_config(
	guint         count,
	const gchar  *base,
	LfConfig     *config,
	GError      **error
);

/**
 * lf_box_launch:
 * @count: clients, 2 .. %LF_MULTIBOX_MAX_CLIENTS
 * @base: (nullable): the profiles' prefix and group, %NULL for "box"
 * @program: the librefall executable to run
 * @config: the launcher's options (multibox.*)
 * @extra: (array zero-terminated=1) (nullable): more arguments for every
 *   client
 * @error: return location for a #GError
 *
 * The whole launch: the controller (lf_box_controller_new_from_config()),
 * its box channel, the profiles, the clients at their slots; then it
 * runs the main loop until every client has ended (SIGINT and SIGTERM
 * are passed on to the clients), and saves the seating with
 * multibox.restore-slots.
 *
 * Returns: 0 when every client ended well, 1 when one failed or could
 *   not start; -1 with @error when nothing could start
 */
gint
lf_box_launch(
	guint                count,
	const gchar         *base,
	const gchar         *program,
	LfConfig            *config,
	const gchar * const *extra,
	GError             **error
);

G_END_DECLS

#endif /* LF_BOX_LAUNCH_H */
