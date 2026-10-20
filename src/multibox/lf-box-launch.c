/*
 * lf-box-launch.c - `librefall --multibox N` with layouts
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.3.  See lf-box-launch.h.
 */

#include "librefall.h"

#include <signal.h>
#include <string.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <sys/wait.h>

#include <glib-unix.h>

/* `/proc/self/exe` names this process.  A string passed to gowl's spawn
 * is exec'd in the compositor, so the literal path would start emacs
 * under `cmacs --gowl`.  Resolve it here, in the launcher. */
gchar *
lf_box_launch_program(const gchar *argv0)
{
	g_autofree gchar *linked = NULL;
	gchar *deleted;
	gchar *found;

	linked = g_file_read_link("/proc/self/exe", NULL);
	if (linked != NULL) {
		deleted = strstr(linked, " (deleted)");
		if (deleted != NULL && deleted[strlen(" (deleted)")] == '\0')
			*deleted = '\0';
	}
	if (linked != NULL && linked[0] == '/' && g_file_test(linked, G_FILE_TEST_IS_EXECUTABLE))
		return g_steal_pointer(&linked);
	if (argv0 != NULL && argv0[0] == '/' && g_file_test(argv0, G_FILE_TEST_IS_EXECUTABLE))
		return g_strdup(argv0);
	if (argv0 != NULL && argv0[0] != '\0') {
		found = g_find_program_in_path(argv0);
		if (found != NULL)
			return found;
		return g_strdup(argv0);
	}
	return g_strdup("librefall");
}

GPtrArray *
lf_box_plan_launch(
	guint                count,
	const gchar         *base,
	const gchar         *program,
	const LfBoxRect     *frames,
	const gchar * const *extra,
	GError             **error
){
	g_autoptr(GPtrArray) plan = NULL;
	g_autoptr(GError) bad = NULL;
	g_autofree gchar *last = NULL;
	guint i;

	g_return_val_if_fail(program != NULL, NULL);
	g_return_val_if_fail(frames != NULL || count == 0, NULL);

	if (base == NULL)
		base = "box";
	if (count < 2 || count > LF_MULTIBOX_MAX_CLIENTS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "--multibox takes 2 .. %d clients", LF_MULTIBOX_MAX_CLIENTS);
		return NULL;
	}
	last = lf_multibox_profile_name(base, count);
	if (!lf_profile_name_is_valid(last, &bad) || !lf_multibox_group_is_valid(base)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "--multibox: '%s' cannot name the profiles (%s)", base,
		            bad != NULL ? bad->message : "a bad group name");
		return NULL;
	}

	plan = g_ptr_array_new_with_free_func((GDestroyNotify)g_strfreev);
	for (i = 1; i <= count; i++) {
		const LfBoxRect *frame;
		GPtrArray *argv;
		guint k;

		frame = &frames[i - 1];
		/* a window smaller than the game's least is opened at that */
		argv = g_ptr_array_new();
		g_ptr_array_add(argv, g_strdup(program));
		g_ptr_array_add(argv, g_strdup("--profile"));
		g_ptr_array_add(argv, lf_multibox_profile_name(base, i));
		g_ptr_array_add(argv, g_strdup("--set"));
		g_ptr_array_add(argv, g_strdup("multibox.broadcast=true"));
		g_ptr_array_add(argv, g_strdup("--set"));
		g_ptr_array_add(argv, g_strdup_printf("multibox.group=%s", base));
		g_ptr_array_add(argv, g_strdup("--set"));
		g_ptr_array_add(argv, g_strdup_printf("multibox.leader=%s", i == 1 ? "true" : "false"));
		g_ptr_array_add(argv, g_strdup("--set"));
		g_ptr_array_add(argv, g_strdup_printf("multibox.box=%u", i));
		g_ptr_array_add(argv, g_strdup("--set"));
		g_ptr_array_add(argv, g_strdup_printf("multibox.window-x=%d", CLAMP(frame->x, 0, 16384)));
		g_ptr_array_add(argv, g_strdup("--set"));
		g_ptr_array_add(argv, g_strdup_printf("multibox.window-y=%d", CLAMP(frame->y, 0, 16384)));
		g_ptr_array_add(argv, g_strdup("--set"));
		g_ptr_array_add(argv, g_strdup_printf("video.width=%d", CLAMP(frame->width, 320, 16384)));
		g_ptr_array_add(argv, g_strdup("--set"));
		g_ptr_array_add(argv, g_strdup_printf("video.height=%d", CLAMP(frame->height, 200, 16384)));
		for (k = 0; extra != NULL && extra[k] != NULL; k++)
			g_ptr_array_add(argv, g_strdup(extra[k]));
		g_ptr_array_add(argv, NULL);
		g_ptr_array_add(plan, g_ptr_array_free(argv, FALSE));
	}
	return g_steal_pointer(&plan);
}

static gchar *
config_string(
	LfConfig    *config,
	const gchar *name
){
	gchar *value;

	value = NULL;
	g_object_get(config, name, &value, NULL);
	return value;
}

static gboolean
config_boolean(
	LfConfig    *config,
	const gchar *name
){
	gboolean value;

	value = FALSE;
	g_object_get(config, name, &value, NULL);
	return value;
}

LfBoxController *
lf_box_controller_new_from_config(
	guint         count,
	const gchar  *base,
	LfConfig     *config,
	GError      **error
){
	g_autoptr(LfBoxPlacer) placer = NULL;
	g_autoptr(LfBoxLayoutSet) layouts = NULL;
	g_autoptr(LfBoxController) controller = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *placement = NULL;
	g_autofree gchar *screen = NULL;
	g_autofree gchar *layout = NULL;
	g_autofree gchar *output = NULL;
	g_autofree gchar *directory = NULL;
	LfProfile *profile;
	gint tag;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	if (base == NULL)
		base = "box";
	placement = config_string(config, "multibox-placement");
	screen = config_string(config, "multibox-screen");
	placer = lf_box_placer_detect(placement, screen, error);
	if (placer == NULL)
		return NULL;
	if (LF_IS_BOX_PLACER_GOWL(placer)) {
		tag = 0;
		g_object_get(config, "multibox-tag", &tag, NULL);
		lf_box_placer_gowl_set_tag(LF_BOX_PLACER_GOWL(placer), (guint)MAX(tag, 0));
		lf_box_placer_gowl_set_keep_placed(LF_BOX_PLACER_GOWL(placer),
		                                   config_boolean(config, "multibox-keep-placed"));
	}

	/* --- the layouts: the built-ins and the user's --- */
	layouts = lf_box_layout_set_new();
	profile = lf_profile_get_active();
	directory = g_build_filename(profile != NULL ? lf_profile_get_config_dir(profile)
	                                             : g_get_user_config_dir(),
	                             LF_BOX_LAYOUT_DIRECTORY, NULL);
	if (lf_box_layout_set_load_directory(layouts, directory, &local) < 0) {
		g_printerr("librefall: --multibox: %s (the built-in layouts stay)\n", local->message);
		g_clear_error(&local);
	}

	/* --- the controller, its options and its seating --- */
	controller = lf_box_controller_new(base, count, layouts, placer);
	output = config_string(config, "multibox-output");
	lf_box_controller_set_output(controller, output);
	lf_box_controller_set_focus_follows_main(controller, config_boolean(config, "multibox-focus-follows-main"));
	lf_box_controller_set_main_follows_focus(controller, config_boolean(config, "multibox-main-follows-focus"));
	lf_box_controller_set_round_robin(controller, config_boolean(config, "multibox-round-robin"));
	if (config_boolean(config, "multibox-restore-slots") &&
	    !lf_box_controller_restore(controller, NULL, &local)) {
		if (!g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND))
			g_printerr("librefall: --multibox: %s\n", local->message);
		g_clear_error(&local);
	}
	layout = config_string(config, "multibox-layout");
	if (layout != NULL && *layout != '\0' && g_strcmp0(layout, "auto") != 0) {
		if (!lf_box_controller_set_layout(controller, layout, error))
			return NULL;
	} else if (!lf_box_controller_lineup(controller, error)) {
		return NULL;
	}
	return g_steal_pointer(&controller);
}

/* --- the launch's main loop --- */

typedef struct {
	GMainLoop       *loop;
	LfBoxController *controller;
	GPid            *pids;
	guint            count;
	guint            running;
	gint             status;
} Launch;

typedef struct {
	Launch *launch;
	guint   box;
	gint    pidfd;    /* a client the compositor started: -1 for our own */
	guint   source;   /* its watch */
} Child;

/* a client ended; @ok: as far as we can tell (the compositor's children
 * do not tell us their status) */
static void
child_ended(
	Child    *child,
	gboolean  ok
){
	Launch *launch;

	launch = child->launch;
	if (!ok)
		launch->status = 1;
	launch->pids[child->box - 1] = 0;
	lf_box_controller_set_box_pid(launch->controller, child->box, 0);
	if (--launch->running == 0)
		g_main_loop_quit(launch->loop);
}

static void
on_child_exit(
	GPid     pid,
	gint     wait_status,
	gpointer user_data
){
	g_spawn_close_pid(pid);
	child_ended((Child *)user_data, WIFEXITED(wait_status) && WEXITSTATUS(wait_status) == 0);
}

/* a client the compositor started: its pidfd became readable */
static gboolean
on_pidfd(
	gint         fd,
	GIOCondition condition,
	gpointer     user_data
){
	Child *child;

	(void)condition;
	child = (Child *)user_data;
	close(fd);
	child->pidfd = -1;
	child->source = 0;
	child_ended(child, TRUE);
	return G_SOURCE_REMOVE;
}

/* without pidfds: a client the compositor started is polled */
static gboolean
on_poll_child(gpointer user_data)
{
	Child *child;

	child = (Child *)user_data;
	if (kill(child->launch->pids[child->box - 1], 0) == 0)
		return G_SOURCE_CONTINUE;
	child->source = 0;
	child_ended(child, TRUE);
	return G_SOURCE_REMOVE;
}

/* watches a process that is not ours (the compositor's child) */
static void
watch_foreign(
	Child *child,
	GPid   pid
){
	gint fd;

	fd = -1;
#ifdef SYS_pidfd_open
	fd = (gint)syscall(SYS_pidfd_open, (pid_t)pid, 0);
#endif
	child->pidfd = fd;
	if (fd >= 0)
		child->source = g_unix_fd_add(fd, G_IO_IN, on_pidfd, child);
	else
		child->source = g_timeout_add_seconds(1, on_poll_child, child);
}

/* M22 follow-up: each box's control socket, its instance its profile
 * (inserted after `--profile NAME`, so a later -s still wins) */
static gchar **
with_control(
	gchar       **argv,
	const gchar  *base,
	guint         box
){
	g_autofree gchar *profile = NULL;
	GPtrArray *out;
	guint i;

	profile = lf_multibox_profile_name(base, box);
	out = g_ptr_array_new();
	for (i = 0; argv[i] != NULL; i++) {
		g_ptr_array_add(out, g_strdup(argv[i]));
		if (i == 2) {
			g_ptr_array_add(out, g_strdup("--set"));
			g_ptr_array_add(out, g_strdup("control.enabled=true"));
			g_ptr_array_add(out, g_strdup("--set"));
			g_ptr_array_add(out, g_strdup_printf("control.instance=%s", profile));
		}
	}
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

/* SIGINT / SIGTERM: the clients end (and save as they do), the loop
 * ends when the last one has */
static gboolean
on_signal(gpointer user_data)
{
	Launch *launch;
	guint i;

	launch = (Launch *)user_data;
	for (i = 0; i < launch->count; i++) {
		if (launch->pids[i] > 0)
			(void)kill(launch->pids[i], SIGTERM);
	}
	return G_SOURCE_CONTINUE;
}

gint
lf_box_launch(
	guint                count,
	const gchar         *base,
	const gchar         *program,
	LfConfig            *config,
	const gchar * const *extra,
	GError             **error
){
	g_autoptr(LfBoxController) controller = NULL;
	g_autoptr(GPtrArray) plan = NULL;
	g_autoptr(GMainLoop) loop = NULL;
	g_autofree LfBoxRect *frames = NULL;
	g_autofree GPid *pids = NULL;
	g_autofree Child *children = NULL;
	g_autoptr(GError) local = NULL;
	Launch launch;
	gboolean compositor_spawn;
	guint sigint;
	guint sigterm;
	guint i;

	g_return_val_if_fail(program != NULL, -1);
	g_return_val_if_fail(LF_IS_CONFIG(config), -1);

	if (base == NULL)
		base = "box";
	if (count < 2 || count > LF_MULTIBOX_MAX_CLIENTS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "--multibox takes 2 .. %d clients", LF_MULTIBOX_MAX_CLIENTS);
		return -1;
	}
	if (!lf_multibox_group_is_valid(base)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "--multibox: '%s' cannot name a group", base);
		return -1;
	}

	/* --- the controller and the slots --- */
	controller = lf_box_controller_new_from_config(count, base, config, error);
	if (controller == NULL)
		return -1;
	frames = g_new0(LfBoxRect, count);
	for (i = 1; i <= count; i++)
		frames[i - 1] = lf_box_controller_get_slot(controller, i)->frame;
	plan = lf_box_plan_launch(count, base, program, frames, extra, error);
	if (plan == NULL)
		return -1;
	if (!lf_multibox_prepare_profiles(count, base, error))
		return -1;
	if (!lf_box_controller_listen(controller, NULL, error))
		return -1;
	g_print("librefall: %u boxes in %s through %s; /box or librefall --box-command for the rest\n", count,
	        lf_box_layout_get_name(lf_box_controller_get_layout(controller)),
	        lf_box_placer_get_name(lf_box_controller_get_placer(controller)));

	/* --- the clients --- */
	loop = g_main_loop_new(NULL, FALSE);
	pids = g_new0(GPid, count);
	children = g_new0(Child, count);
	memset(&launch, 0, sizeof(launch));
	launch.loop = loop;
	launch.controller = controller;
	launch.pids = pids;
	launch.count = count;
	compositor_spawn = config_boolean(config, "multibox-compositor-spawn");
	for (i = 0; i < plan->len; i++) {
		gchar **argv;
		GPid pid;

		/* each box's control socket (multibox.control) */
		if (config_boolean(config, "multibox-control")) {
			gchar **with;

			with = with_control((gchar **)g_ptr_array_index(plan, i), base, i + 1);
			g_strfreev((gchar **)g_ptr_array_index(plan, i));
			g_ptr_array_index(plan, i) = with;
		}
		argv = (gchar **)g_ptr_array_index(plan, i);
		children[i].launch = &launch;
		children[i].box = i + 1;
		children[i].pidfd = -1;

		/* the compositor starts it floating in its slot (no tiled first
		 * frame); else, or when that fails, the launcher does */
		if (compositor_spawn &&
		    lf_box_placer_spawn(lf_box_controller_get_placer(controller), (const gchar * const *)argv,
		                        lf_box_controller_get_slot(controller, i + 1), &pid, &local)) {
			watch_foreign(&children[i], pid);
		} else {
			if (local != NULL && !g_error_matches(local, LF_ERROR, LF_ERROR_UNSUPPORTED))
				g_printerr("librefall: --multibox: client %u through the compositor: %s; starting it here\n",
				           i + 1, local->message);
			g_clear_error(&local);
			if (!g_spawn_async(NULL, argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL, &pid, &local)) {
				g_printerr("librefall: --multibox: client %u: %s\n", i + 1, local->message);
				g_clear_error(&local);
				launch.status = 1;
				continue;
			}
			g_child_watch_add(pid, on_child_exit, &children[i]);
		}
		pids[i] = pid;
		lf_box_controller_set_box_pid(controller, i + 1, pid);
		launch.running++;
	}
	if (launch.running == 0) {
		lf_box_controller_close(controller);
		return 1;
	}
	/* the placer learns the clients' pids, so it knows their windows the
	 * moment they open (they open tiled and float into their slots) */
	if (!lf_box_controller_lineup(controller, &local)) {
		g_printerr("librefall: --multibox: %s\n", local->message);
		g_clear_error(&local);
	}

	/* --- until the last client ends --- */
	sigint = g_unix_signal_add(SIGINT, on_signal, &launch);
	sigterm = g_unix_signal_add(SIGTERM, on_signal, &launch);
	g_main_loop_run(loop);
	g_source_remove(sigint);
	g_source_remove(sigterm);

	if (config_boolean(config, "multibox-restore-slots") && !lf_box_controller_save(controller, NULL, &local))
		g_printerr("librefall: --multibox: %s\n", local->message);
	lf_box_controller_close(controller);
	return launch.status;
}
