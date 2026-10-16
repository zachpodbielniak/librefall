/*
 * lf-script-api-ui-addons-private.h - the addon half of lf.ui
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.
 *
 * lf-script-api-ui-addons.c implements the M10 lf.ui functions (frames,
 * events, replacement, bindings, addons, saved variables, game queries)
 * on top of LfUiAddonHost.  They join the existing `ui` area table in
 * lf-script-api-ui.c through LF_SCRIPT_API_UI_ADDON_FUNCTIONS, so the
 * module list in lf-script-api-private.h does not change and every name
 * is bound as lf.ui.<member> and lf_ui_<member>.
 */

#ifndef LF_SCRIPT_API_UI_ADDONS_PRIVATE_H
#define LF_SCRIPT_API_UI_ADDONS_PRIVATE_H

#include "scripting/lf-script-api-private.h"

G_BEGIN_DECLS

/* declares one host function of this file */
#define LF_SCRIPT_UI_ADDON_DECLARE(fn) \
	G_GNUC_INTERNAL gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                            GValue *return_value, gpointer user_data, GError **error);

#define LF_SCRIPT_UI_ADDON_LIST(X) \
	X(create_frame) X(get) X(destroy) X(show) X(hide) X(is_shown) X(is_visible) \
	X(set_point) X(clear_points) X(set_all_points) X(set_size) X(width) X(height) \
	X(set_alpha) X(set_scale) X(set_strata) X(set_level) X(set_parent) \
	X(set_text) X(get_text) X(set_texture) X(set_color) X(set_mouse) X(set_keyboard) \
	X(set_script) X(register_event) X(unregister_event) X(fire_event) X(arg) X(events) \
	X(replace) X(restore) X(replaced) X(set_binding) X(binding) X(load_frames) \
	X(addons) X(addon_state) X(load_addon) X(enable_addon) \
	X(saved_get) X(saved_set) X(saved_keys) \
	X(player) X(inventory) X(inventory_item) X(quests) X(use_item) X(equip) X(unequip) \
	X(cast)

#define LF_SCRIPT_UI_ADDON_DECLARE_ONE(member) LF_SCRIPT_UI_ADDON_DECLARE(lf_script_ui_##member)

LF_SCRIPT_UI_ADDON_LIST(LF_SCRIPT_UI_ADDON_DECLARE_ONE)

/* the table rows, spliced into lf_script_api_ui_functions[] */
#define LF_SCRIPT_UI_ADDON_ROW(member) { "lf_ui_" #member, lf_script_ui_##member },
#define LF_SCRIPT_API_UI_ADDON_FUNCTIONS LF_SCRIPT_UI_ADDON_LIST(LF_SCRIPT_UI_ADDON_ROW)

G_END_DECLS

#endif /* LF_SCRIPT_API_UI_ADDONS_PRIVATE_H */
