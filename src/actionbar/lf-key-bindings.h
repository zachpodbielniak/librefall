/*
 * lf-key-bindings.h - the grouped catalogue of rebindable actions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.3.  Every input action the player can bind, in groups
 * (movement, combat, interaction, magic, interface, camera, action
 * bars, gamepad, mods, other) with readable labels, over libregnum's
 * #LrgBindingCatalog and kept in step with the configuration's `input:`
 * bindings (lf_config_set_binding(), which the game's #LfInput follows
 * at once).  Binding a key another action holds is a conflict the
 * caller resolves (refuse, replace, swap, keep).  Mods register their
 * own actions (`lf.actionbar.register_action`); the action's presses
 * reach them as %LF_HOOK_INPUT_ACTION.  Key names get short labels and,
 * for gamepad inputs, glyph names for the key binding window and the
 * action bar buttons.  Object data of the session
 * (lf_key_bindings_attach()).  See docs/ui/key-bindings.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_KEY_BINDINGS_H
#define LF_KEY_BINDINGS_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "config/lf-config.h"

G_BEGIN_DECLS

/**
 * LfBindingConflict:
 * @LF_BINDING_CONFLICT_REFUSE: nothing changes when the key is taken
 * @LF_BINDING_CONFLICT_REPLACE: the other actions lose the key
 * @LF_BINDING_CONFLICT_SWAP: the other actions get the old key of the slot
 * @LF_BINDING_CONFLICT_KEEP: both keep it
 *
 * What lf_key_bindings_bind() does when a key is taken (the values of
 * libregnum's LrgBindingConflictPolicy).
 */
typedef enum {
	LF_BINDING_CONFLICT_REFUSE,
	LF_BINDING_CONFLICT_REPLACE,
	LF_BINDING_CONFLICT_SWAP,
	LF_BINDING_CONFLICT_KEEP
} LfBindingConflict;

GType lf_binding_conflict_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BINDING_CONFLICT (lf_binding_conflict_get_type())

/**
 * LF_KEY_BINDINGS_MOD_GROUP:
 *
 * The group of actions mods register.
 */
#define LF_KEY_BINDINGS_MOD_GROUP "mods"

#define LF_TYPE_KEY_BINDINGS (lf_key_bindings_get_type())

G_DECLARE_FINAL_TYPE(LfKeyBindings, lf_key_bindings, LF, KEY_BINDINGS, GObject)

/**
 * LfKeyBindings::changed:
 * @self: the bindings
 *
 * The catalogue changed (keys, actions added or removed).
 */

/**
 * lf_key_bindings_new:
 * @config: the configuration whose `input:` bindings it mirrors
 *
 * The built-in actions in their groups, every action @config binds
 * beyond them (group "other"), and the action bar slots.
 *
 * Returns: (transfer full): the bindings
 */
LfKeyBindings *
lf_key_bindings_new(LfConfig *config);

/**
 * lf_key_bindings_attach:
 * @session: a session
 *
 * Returns: (transfer none): the session's bindings, made once
 */
LfKeyBindings *
lf_key_bindings_attach(LfSession *session);

/**
 * lf_key_bindings_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the session's bindings
 */
LfKeyBindings *
lf_key_bindings_get_for_session(LfSession *session);

/**
 * lf_key_bindings_get_catalog:
 * @self: an #LfKeyBindings
 *
 * Returns: (transfer none) (type GObject.Object): the #LrgBindingCatalog
 */
gpointer
lf_key_bindings_get_catalog(LfKeyBindings *self);

/**
 * lf_key_bindings_get_groups:
 * @self: an #LfKeyBindings
 *
 * Returns: (transfer full): the group ids in screen order
 */
gchar **
lf_key_bindings_get_groups(LfKeyBindings *self);

/**
 * lf_key_bindings_get_group_label:
 * @self: an #LfKeyBindings
 * @group: a group id
 *
 * Returns: (transfer none) (nullable): its label
 */
const gchar *
lf_key_bindings_get_group_label(
	LfKeyBindings *self,
	const gchar   *group
);

/**
 * lf_key_bindings_get_actions:
 * @self: an #LfKeyBindings
 * @group: (nullable): a group, %NULL for all
 *
 * Returns: (transfer full): the actions in order
 */
gchar **
lf_key_bindings_get_actions(
	LfKeyBindings *self,
	const gchar   *group
);

/**
 * lf_key_bindings_get_label:
 * @self: an #LfKeyBindings
 * @action: an action
 *
 * Returns: (transfer none) (nullable): its readable label
 */
const gchar *
lf_key_bindings_get_label(
	LfKeyBindings *self,
	const gchar   *action
);

/**
 * lf_key_bindings_get_keys:
 * @self: an #LfKeyBindings
 * @action: an action
 *
 * Returns: (transfer none) (nullable) (array zero-terminated=1): its keys
 */
const gchar * const *
lf_key_bindings_get_keys(
	LfKeyBindings *self,
	const gchar   *action
);

/**
 * lf_key_bindings_find_conflicts:
 * @self: an #LfKeyBindings
 * @key: a key name
 * @except: (nullable): an action to leave out
 *
 * Returns: (transfer full): the actions holding @key
 */
gchar **
lf_key_bindings_find_conflicts(
	LfKeyBindings *self,
	const gchar   *key,
	const gchar   *except
);

/**
 * lf_key_bindings_bind:
 * @self: an #LfKeyBindings
 * @action: an action of the catalogue
 * @slot: which of its keys (0 primary, 1 secondary, past the last: added)
 * @key: a key name lf_input_parse_key() knows
 * @policy: what happens to other actions holding @key
 * @out_conflicts: (out) (optional) (transfer full): who held it
 * @error: return location for a #GError
 *
 * Binds and writes every changed action to the configuration.
 *
 * Returns: %TRUE when bound; %FALSE with %LF_ERROR_NOT_FOUND (action),
 *   %LF_ERROR_INVALID_DATA (key name) or, refused for a conflict,
 *   %LF_ERROR_NOT_ALLOWED with @out_conflicts set
 */
gboolean
lf_key_bindings_bind(
	LfKeyBindings       *self,
	const gchar         *action,
	guint                slot,
	const gchar         *key,
	LfBindingConflict    policy,
	gchar             ***out_conflicts,
	GError             **error
);

/**
 * lf_key_bindings_unbind:
 * @self: an #LfKeyBindings
 * @action: an action
 * @key: (nullable): one key, %NULL for all
 *
 * Returns: %TRUE when a key was dropped
 */
gboolean
lf_key_bindings_unbind(
	LfKeyBindings *self,
	const gchar   *action,
	const gchar   *key
);

/**
 * lf_key_bindings_register_action:
 * @self: an #LfKeyBindings
 * @action: a new action id (letters, digits, "-", "_", ".")
 * @label: (nullable): its label
 * @owner: (nullable): the mod that registers it
 * @keys: (nullable) (array zero-terminated=1): default keys, used when
 *   the configuration does not bind the action yet; keys another action
 *   holds are left out (reported with g_message())
 * @error: return location for a #GError
 *
 * Adds a mod's action to the "mods" group.
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA for a bad id,
 *   %LF_ERROR_NOT_ALLOWED for one that exists
 */
gboolean
lf_key_bindings_register_action(
	LfKeyBindings        *self,
	const gchar          *action,
	const gchar          *label,
	const gchar          *owner,
	const gchar * const  *keys,
	GError              **error
);

/**
 * lf_key_bindings_remove_owner:
 * @self: an #LfKeyBindings
 * @owner: a mod id
 *
 * Removes the mod's actions (their configuration bindings stay, so
 * the mod finds them again).
 *
 * Returns: the actions removed
 */
guint
lf_key_bindings_remove_owner(
	LfKeyBindings *self,
	const gchar   *owner
);

/**
 * lf_key_bindings_reload:
 * @self: an #LfKeyBindings
 *
 * Reads every action's keys from the configuration again (after a
 * YAML load or the options window).
 */
void
lf_key_bindings_reload(LfKeyBindings *self);

/**
 * lf_key_bindings_key_label:
 * @key: a key name ("Minus", "LeftShift", "PadA", "MouseLeft")
 *
 * Returns: (transfer full): a short label for a button ("-", "Sh", "A",
 *   "M1"); gamepad inputs get their glyph's name ("A", "LB", "DU")
 */
gchar *
lf_key_bindings_key_label(const gchar *key);

/**
 * lf_key_bindings_key_is_gamepad:
 * @key: a key name
 *
 * Returns: %TRUE for a gamepad input ("Pad...")
 */
gboolean
lf_key_bindings_key_is_gamepad(const gchar *key);

/**
 * lf_key_bindings_get_key_for_device:
 * @self: an #LfKeyBindings
 * @action: an action
 * @gamepad: %TRUE for the first gamepad input, %FALSE for the first
 *   keyboard or mouse one
 *
 * Returns: (transfer none) (nullable): the key name
 */
const gchar *
lf_key_bindings_get_key_for_device(
	LfKeyBindings *self,
	const gchar   *action,
	gboolean       gamepad
);

G_END_DECLS

#endif /* LF_KEY_BINDINGS_H */
