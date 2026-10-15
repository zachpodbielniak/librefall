/*
 * example-crispy/main.c - a crispy C mod using librefall's C API
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Compiled by crispy when the mod loads (cached under
 * ~/.cache/librefall/mods/).  The host runs lrg_mod_init() after loading;
 * it asks for the game's hook bus with the lf_hooks host function and
 * connects plain C handlers.  They need no owner: the mod host sets the
 * bus's default owner to "example-crispy" while this mod loads, so
 * unloading the mod removes them.
 *
 * asset-texture is a transform hook: the subject is the GrlImage being
 * loaded, and setting a new subject replaces it.  This mod replaces every
 * texture with a grayscale copy.
 */

#include <librefall/librefall.h>
#include <libregnum.h>

/* textures seen since load, reported when the world is ready */
static guint textures_seen = 0;

static gboolean
on_asset_texture(
	LfHookEvent *event,
	gpointer     user_data
){
	GrlImage *original;
	g_autoptr(GrlImage) gray = NULL;

	(void)user_data;
	original = (GrlImage *)lf_hook_event_get_subject(event);
	if (original == NULL || !GRL_IS_IMAGE(original))
		return FALSE;

	/* never edit the subject in place: earlier handlers may share it */
	gray = grl_image_copy(original);
	grl_image_color_grayscale(gray);
	lf_hook_event_set_subject(event, gray);
	textures_seen++;
	return FALSE;
}

static gboolean
on_world_ready(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	g_message("[example-crispy] %s: %u texture(s) turned grayscale",
	          lf_hook_event_get_string(event, "title"), textures_seen);
	return FALSE;
}

/*
 * lrg_mod_init:
 * Optional mod entry hook, called with the LrgNativeFunction ABI after
 * the module loaded.  Returning FALSE (with @error set) fails the mod.
 */
G_MODULE_EXPORT gboolean
lrg_mod_init(
	struct _LrgScripting  *scripting,
	guint                  n_args,
	const GValue          *args,
	GValue                *return_value,
	GError               **error
){
	GValue bus = G_VALUE_INIT;
	LfHookBus *hooks;

	(void)n_args;
	(void)args;
	(void)return_value;

	/* the host's bus; lf_hook_bus_get_default() is the same in the game */
	if (!lrg_scripting_native_call_host(scripting, "lf_hooks", 0, NULL, &bus, error))
		return FALSE;
	hooks = LF_HOOK_BUS(g_value_get_object(&bus));

	lf_hook_bus_connect(hooks, LF_HOOK_ASSET_TEXTURE, on_asset_texture, NULL, NULL,
	                    LF_HOOK_PRIORITY_LATE);
	lf_hook_bus_connect(hooks, LF_HOOK_WORLD_READY, on_world_ready, NULL, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);
	g_value_unset(&bus);

	g_message("[example-crispy] loaded on librefall %s", lf_get_version());
	return TRUE;
}
