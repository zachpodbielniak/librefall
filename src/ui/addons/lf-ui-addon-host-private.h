/*
 * lf-ui-addon-host-private.h - addon host internals for the lf.ui script API
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  Used by
 * src/scripting/lf-script-api-ui-addons.c, which implements the addon
 * half of lf.ui on top of the host.
 */

#ifndef LF_UI_ADDON_HOST_PRIVATE_H
#define LF_UI_ADDON_HOST_PRIVATE_H

#include "librefall.h"
#include "ui/addons/lf-ui-addon-host.h"

G_BEGIN_DECLS

/* object data key: the host an addon's LfScriptApi belongs to */
#define LF_UI_ADDON_HOST_API_KEY "lf-ui-addon-host"

/*
 * the argument bag of the frame script running now (OnEvent fields,
 * "delta", "button", ...), or NULL outside frame scripts
 */
G_GNUC_INTERNAL LfHookEvent *
lf_ui_addon_host_get_current_args(void);

/*
 * lets @owner's frame scripts and bindings run in @scripting (weak):
 * mods and --script files that call lf.ui outside an addon
 */
G_GNUC_INTERNAL void
lf_ui_addon_host_register_script_owner(
	LfUiAddonHost *self,
	const gchar   *owner,
	gpointer       scripting
);

/* the directory of addon @owner, or NULL when @owner is not an addon */
G_GNUC_INTERNAL const gchar *
lf_ui_addon_host_get_addon_dir(
	LfUiAddonHost *self,
	const gchar   *owner
);

G_END_DECLS

#endif /* LF_UI_ADDON_HOST_PRIVATE_H */
