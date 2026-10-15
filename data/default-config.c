/*
 * config.c - librefall C configuration
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Copy to ~/.config/librefall/config.c and edit.  librefall compiles
 * this file with gcc (via crispy) the first time it changes and caches
 * the result in ~/.cache/librefall/config, so later starts are instant.
 * `librefall --recompile` forces a rebuild and exits.
 *
 * The C configuration runs after config.yaml and before command line
 * options, so anything set here overrides the YAML and is overridden by
 * flags such as --camera.  It is trusted code running inside the game.
 *
 * Extra compiler flags (shell-expanded, so $(pkg-config ...) works):
 * #define CRISPY_PARAMS "$(pkg-config --cflags --libs json-glib-1.0)"
 */

#include <librefall/librefall.h>

/*
 * on_location_enter:
 * Example hook: logs every location the player walks into.  Event
 * fields per hook are listed in docs/hooks/reference.org.
 */
static gboolean
on_location_enter(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;

	g_message("entered %s",
	          lf_hook_event_get_string(event, "location-name"));
	return FALSE;
}

/*
 * lf_config_init:
 * @config: the live configuration (YAML already applied)
 * @hooks: the hook bus; handlers connected here are tagged "c-config"
 *
 * Return FALSE to reject this configuration: every option it changed is
 * restored and every hook it connected is removed.
 */
G_MODULE_EXPORT gboolean
lf_config_init(
	LfConfig  *config,
	LfHookBus *hooks
){
	/* options use the same names as config.yaml */
	lf_config_set_camera_mode(config, LF_CAMERA_MODE_THIRD_PERSON);
	g_object_set(config,
	             "camera-distance", 5.0,
	             "camera-shoulder-offset", 0.75,
	             NULL);

	/* hooks run at well-defined points; lower priority runs first */
	lf_hook_bus_connect(hooks, LF_HOOK_LOCATION_ENTER,
	                    on_location_enter, NULL, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);

	return TRUE;
}
