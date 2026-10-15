/*
 * example-config.c - a fuller librefall C configuration
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Demonstrates each hook reduction kind:
 *   broadcast   - startup and location announcements
 *   consumable  - an input action handled before the default handler
 *   decision    - forbidding travel at night
 *   transform   - observing texture loads (mods replace them here)
 */

#include <librefall/librefall.h>

/* broadcast: every handler runs */
static gboolean
on_startup(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	(void)user_data;

	g_message("librefall %s starting with example-config.c", lf_get_version());
	return FALSE;
}

/* consumable: return TRUE to stop later handlers and the default action */
static gboolean
on_input_action(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;

	if (g_strcmp0(lf_hook_event_get_string(event, "action"), "screenshot") == 0) {
		g_message("screenshot requested; letting the engine handle it");
		return FALSE;
	}
	return FALSE;
}

/* decision: vote deny, allow, or stay silent */
static gboolean
on_travel_request(
	LfHookEvent *event,
	gpointer     user_data
){
	gint64 hour;

	(void)user_data;

	hour = lf_hook_event_get_int(event, "hour", 12);
	if (hour < 6 || hour >= 22)
		lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	return FALSE;
}

/* transform: inspect (or replace with lf_hook_event_set_subject) assets */
static gboolean
on_asset_texture(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;

	g_debug("loading texture archive %" G_GINT64_FORMAT " record %" G_GINT64_FORMAT,
	        lf_hook_event_get_int(event, "archive", -1),
	        lf_hook_event_get_int(event, "record", -1));
	return FALSE;
}

G_MODULE_EXPORT gboolean
lf_config_init(
	LfConfig  *config,
	LfHookBus *hooks
){
	lf_config_set_start_location(config, "Daggerfall");
	lf_config_set_feature_enabled(config, "quick-loot", TRUE);

	/* bind an extra key to an existing action */
	{
		const gchar *keys[] = { "W", "Up", "KP8", NULL };

		lf_config_set_binding(config, "move-forward", keys);
	}

	lf_hook_bus_connect(hooks, LF_HOOK_STARTUP, on_startup, NULL, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);
	lf_hook_bus_connect(hooks, LF_HOOK_INPUT_ACTION, on_input_action, NULL, NULL,
	                    LF_HOOK_PRIORITY_EARLY);
	lf_hook_bus_connect(hooks, LF_HOOK_TRAVEL_REQUEST, on_travel_request, NULL, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);
	lf_hook_bus_connect(hooks, LF_HOOK_ASSET_TEXTURE, on_asset_texture, NULL, NULL,
	                    LF_HOOK_PRIORITY_LATE);

	return TRUE;
}
