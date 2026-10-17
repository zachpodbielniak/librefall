/*
 * lf-achievements.h - achievements: the catalogue, criteria from hooks,
 * character and account progress
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.5, on libregnum's achievement module (#LrgAchievementManager,
 * #LrgAchievementCriterion, #LrgAchievementToasts).  The catalogue is
 * YAML (data/achievements.yaml embedded into the library, mods add their
 * own through lf.achievements.*); criteria count hook events.  See
 * docs/achievements/achievements.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ACHIEVEMENTS_H
#define LF_ACHIEVEMENTS_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"

G_BEGIN_DECLS

/**
 * LF_ACHIEVEMENTS_SAVE_SECTION:
 *
 * The save section of the character's achievements (version 1).
 */
#define LF_ACHIEVEMENTS_SAVE_SECTION "achievements"

/**
 * LF_ACHIEVEMENTS_FILE_NAME:
 *
 * The account's achievements file in `$XDG_DATA_HOME/librefall/`.
 */
#define LF_ACHIEVEMENTS_FILE_NAME "achievements.yaml"

/**
 * LF_ACHIEVEMENTS_BUILTIN_OWNER:
 *
 * The owner of the built-in catalogue's achievements.
 */
#define LF_ACHIEVEMENTS_BUILTIN_OWNER "librefall"

#define LF_TYPE_ACHIEVEMENTS (lf_achievements_get_type())

G_DECLARE_FINAL_TYPE(LfAchievements, lf_achievements, LF, ACHIEVEMENTS, GObject)

/**
 * LfAchievements:
 *
 * A game's achievements.
 *
 * - The catalogue: categories (id and name) and achievements read from
 *   YAML (lf_achievements_load_catalogue(); the built-in one from
 *   data/achievements.yaml at construction).  Each achievement has an
 *   id, a name, a description, a category, points, a scope (character
 *   or account), may be hidden, and has criteria.
 * - A criterion with a `hook` counts that hook's events whose fields
 *   match its `where` patterns (glob patterns against the field's text;
 *   `player: true` also wants the player as the event's subject): each
 *   match adds one (`count`), sets the progress to a field's value
 *   (`value: FIELD`, the highest seen), or counts a field's distinct
 *   values (`distinct: FIELD`).  Criteria without a hook move only
 *   through lf_achievements_progress() (scripts).
 * - The character's progress is saved with the game (section
 *   %LF_ACHIEVEMENTS_SAVE_SECTION) and reset by a new game; the
 *   account's lives in a file (lf_achievements_set_account_file(),
 *   `version: 1`), written after every change.
 * - An unlock emits %LF_HOOK_ACHIEVEMENT_UNLOCKED and queues a toast
 *   (lf_achievements_get_toasts()); restored progress does neither.
 * - With `achievements.enabled` off nothing counts.
 *
 * Signal #LfAchievements::changed after progress, unlocks, loads and
 * catalogue changes.
 */

/**
 * LfAchievements::changed:
 * @self: the achievements
 */

/**
 * lf_achievements_new:
 * @config: (nullable): the configuration (`achievements.enabled`,
 *   `ui.achievement-toast-seconds`)
 * @hooks: (nullable): the hook bus the criteria listen to
 * @error: return location for a #GError
 *
 * Loads the built-in catalogue.  No account file until
 * lf_achievements_set_account_file().
 *
 * Returns: (transfer full) (nullable): the achievements, %NULL when the
 *   built-in catalogue is broken
 */
LfAchievements *
lf_achievements_new(
	LfConfig   *config,
	LfHookBus  *hooks,
	GError    **error
);

/**
 * lf_achievements_attach:
 * @session: a session
 *
 * Creates the session's achievements (once): the session's hooks, the
 * save section, the account file
 * `achievements.yaml` in the active profile's data directory
 * (`$XDG_DATA_HOME/librefall/achievements.yaml` for the default profile;
 * read now).
 *
 * Returns: (transfer none) (nullable): the achievements
 */
LfAchievements *
lf_achievements_attach(LfSession *session);

/**
 * lf_achievements_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the session's achievements
 */
LfAchievements *
lf_achievements_get_for_session(LfSession *session);

/**
 * lf_achievements_load_catalogue:
 * @self: an #LfAchievements
 * @text: the YAML text (`version: 1`, optional `categories`, `achievements`)
 * @length: its length, -1 for a NUL-terminated text
 * @owner: who adds them (%LF_ACHIEVEMENTS_BUILTIN_OWNER, a mod id)
 * @error: return location for a #GError
 *
 * Validates everything first: malformed YAML, a missing id or name, an
 * id that exists, an unknown category, hook or scope, a count below 1
 * fail with %LF_ERROR_INVALID_DATA (another version with
 * %LF_ERROR_UNKNOWN_VERSION) and add nothing.
 *
 * Returns: the achievements added, 0 with @error set on failure
 */
guint
lf_achievements_load_catalogue(
	LfAchievements  *self,
	const gchar     *text,
	gssize           length,
	const gchar     *owner,
	GError         **error
);

/**
 * lf_achievements_add:
 * @self: an #LfAchievements
 * @achievement: (transfer none) (type GObject.Object): an
 *   #LrgAchievement built in code (its
 *   criteria move through lf_achievements_progress())
 * @owner: who adds it
 * @error: return location for a #GError
 *
 * Returns: %TRUE when added; an id that exists or an unknown category
 *   fails with %LF_ERROR_INVALID_DATA
 */
gboolean
lf_achievements_add(
	LfAchievements  *self,
	gpointer         achievement,
	const gchar     *owner,
	GError         **error
);

/**
 * lf_achievements_remove_owner:
 * @self: an #LfAchievements
 * @owner: an owner
 *
 * Removes the owner's achievements and categories (a mod unloaded);
 * their progress waits for them to come back.
 *
 * Returns: the achievements removed
 */
guint
lf_achievements_remove_owner(
	LfAchievements *self,
	const gchar    *owner
);

/**
 * lf_achievements_add_category:
 * @self: an #LfAchievements
 * @id: a category id
 * @name: its name
 * @owner: (nullable): who adds it
 *
 * Returns: %FALSE when @id exists
 */
gboolean
lf_achievements_add_category(
	LfAchievements *self,
	const gchar    *id,
	const gchar    *name,
	const gchar    *owner
);

/**
 * lf_achievements_get_categories:
 * @self: an #LfAchievements
 *
 * Returns: (transfer full) (array zero-terminated=1): the category ids
 *   in catalogue order
 */
gchar **
lf_achievements_get_categories(LfAchievements *self);

/**
 * lf_achievements_get_category_name:
 * @self: an #LfAchievements
 * @id: a category id
 *
 * Returns: (transfer none) (nullable): its name
 */
const gchar *
lf_achievements_get_category_name(
	LfAchievements *self,
	const gchar    *id
);

/**
 * lf_achievements_get_manager:
 * @self: an #LfAchievements
 *
 * Returns: (transfer none) (type GObject.Object): the libregnum
 *   #LrgAchievementManager holding them
 */
gpointer
lf_achievements_get_manager(LfAchievements *self);

/**
 * lf_achievements_get_toasts:
 * @self: an #LfAchievements
 *
 * Returns: (transfer none) (type GObject.Object): the
 *   #LrgAchievementToasts of the unlocks
 */
gpointer
lf_achievements_get_toasts(LfAchievements *self);

/**
 * lf_achievements_get:
 * @self: an #LfAchievements
 * @id: an achievement id
 *
 * Returns: (transfer none) (nullable) (type GObject.Object): the
 *   #LrgAchievement
 */
gpointer
lf_achievements_get(
	LfAchievements *self,
	const gchar    *id
);

/**
 * lf_achievements_get_owner:
 * @self: an #LfAchievements
 * @id: an achievement id
 *
 * Returns: (transfer none) (nullable): who added it
 */
const gchar *
lf_achievements_get_owner(
	LfAchievements *self,
	const gchar    *id
);

/**
 * lf_achievements_describe:
 * @self: an #LfAchievements
 * @id: an achievement id
 *
 * Returns: (transfer full) (nullable): its criteria and progress, one
 *   line each ("Foes defeated: 3/10"), "Earned 2026-10-17" once
 *   unlocked; a hidden achievement not earned is "Hidden"
 */
gchar *
lf_achievements_describe(
	LfAchievements *self,
	const gchar    *id
);

/**
 * lf_achievements_unlock:
 * @self: an #LfAchievements
 * @id: an achievement id
 *
 * Returns: %TRUE when it was locked and is now unlocked
 */
gboolean
lf_achievements_unlock(
	LfAchievements *self,
	const gchar    *id
);

/**
 * lf_achievements_progress:
 * @self: an #LfAchievements
 * @id: an achievement id
 * @criterion: a criterion id
 * @amount: added to its progress
 *
 * Returns: %TRUE when the progress changed
 */
gboolean
lf_achievements_progress(
	LfAchievements *self,
	const gchar    *id,
	const gchar    *criterion,
	gint64          amount
);

/**
 * lf_achievements_handle_event:
 * @self: an #LfAchievements
 * @event: a hook event
 *
 * Applies @event to every criterion listening to its hook point (the
 * hook bus calls this; scripts and tests may too).
 *
 * Returns: the criteria that moved
 */
guint
lf_achievements_handle_event(
	LfAchievements *self,
	LfHookEvent    *event
);

/**
 * lf_achievements_set_account_file:
 * @self: an #LfAchievements
 * @path: (nullable): the account's file, %NULL for none
 *
 * Changes where the account's progress is kept (profiles do in U8.6).
 */
void
lf_achievements_set_account_file(
	LfAchievements *self,
	const gchar    *path
);

/**
 * lf_achievements_get_account_file:
 * @self: an #LfAchievements
 *
 * Returns: (transfer none) (nullable): the account's file
 */
const gchar *
lf_achievements_get_account_file(LfAchievements *self);

/**
 * lf_achievements_load_account:
 * @self: an #LfAchievements
 * @error: return location for a #GError
 *
 * Reads the account's file (a missing file is an empty account).  A
 * broken file fails with %LF_ERROR_INVALID_DATA and changes nothing.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_achievements_load_account(
	LfAchievements  *self,
	GError         **error
);

/**
 * lf_achievements_save_account:
 * @self: an #LfAchievements
 * @error: return location for a #GError
 *
 * Writes the account's file (nothing without one).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_achievements_save_account(
	LfAchievements  *self,
	GError         **error
);

/**
 * lf_achievements_save_state:
 * @self: an #LfAchievements
 *
 * Returns: (transfer full): the character's progress
 *   (%LRG_ACHIEVEMENT_STATE_TYPE)
 */
GVariant *
lf_achievements_save_state(LfAchievements *self);

/**
 * lf_achievements_restore_state:
 * @self: an #LfAchievements
 * @state: what lf_achievements_save_state() returned
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; another variant type fails with
 *   %LF_ERROR_INVALID_DATA and changes nothing
 */
gboolean
lf_achievements_restore_state(
	LfAchievements  *self,
	GVariant        *state,
	GError         **error
);

/**
 * lf_achievements_reset_character:
 * @self: an #LfAchievements
 *
 * A new character: the character's progress back to nothing.
 */
void
lf_achievements_reset_character(LfAchievements *self);

/**
 * lf_achievements_count:
 * @self: an #LfAchievements
 * @category: (nullable): a category, %NULL for all
 * @unlocked: (out) (optional): the earned ones
 * @points: (out) (optional): their points
 * @total_points: (out) (optional): every one's points
 *
 * Returns: the achievements counted
 */
guint
lf_achievements_count(
	LfAchievements *self,
	const gchar    *category,
	guint          *unlocked,
	guint          *points,
	guint          *total_points
);

G_END_DECLS

#endif /* LF_ACHIEVEMENTS_H */
