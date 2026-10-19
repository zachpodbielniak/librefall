/*
 * lf-tutorials.h - first-use tutorial popups
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  The built-in tutorials (our own text) on libregnum's
 * #LrgTutorialManager: each is one or more pages of text, triggered the
 * first time the player uses a part of the game (a window opens, a
 * dungeon or town is entered, the first spell, the first level).  A
 * triggered tutorial waits as the pending one until the presentation
 * shows its popup (%LF_UI_WINDOW_KIND_TUTORIAL); closing it marks it
 * seen for the profile (`tutorials.yaml` in the profile's data
 * directory).  Tutorials trigger only with `ui.tutorials` (or the
 * `ui.modern-hud` preset); the Tutorials page shows any of them again.
 * See docs/frontend/tutorials.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TUTORIALS_H
#define LF_TUTORIALS_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"

G_BEGIN_DECLS

/**
 * LF_TUTORIALS_FILE_NAME:
 *
 * The seen tutorials' file in the profile's data directory.
 */
#define LF_TUTORIALS_FILE_NAME "tutorials.yaml"

#define LF_TYPE_TUTORIALS (lf_tutorials_get_type())
G_DECLARE_FINAL_TYPE(LfTutorials, lf_tutorials, LF, TUTORIALS, GObject)

/**
 * lf_tutorials_new:
 * @session: (nullable): the session whose hooks trigger the tutorials
 *   (weak), %NULL for none (tests, the catalogue)
 * @path: (nullable): the seen file, %NULL for the active profile's
 *   %LF_TUTORIALS_FILE_NAME
 *
 * Registers the built-in tutorials and reads which were seen (a missing
 * file: none; an unreadable one is reported and never overwritten).
 *
 * Returns: (transfer full): the tutorials
 */
LfTutorials *
lf_tutorials_new(
	LfSession   *session,
	const gchar *path
);

/**
 * lf_tutorials_attach:
 * @session: a session
 *
 * Returns: (transfer none): the session's tutorials, made on first use
 *   (object data of @session)
 */
LfTutorials *
lf_tutorials_attach(LfSession *session);

/**
 * lf_tutorials_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the tutorials lf_tutorials_attach()
 *   made
 */
LfTutorials *
lf_tutorials_get_for_session(LfSession *session);

/**
 * lf_tutorials_list:
 * @self: an #LfTutorials
 *
 * Returns: (transfer full): every tutorial id, in the catalogue's order
 */
gchar **
lf_tutorials_list(LfTutorials *self);

/**
 * lf_tutorials_get_name:
 * @self: an #LfTutorials
 * @id: a tutorial id
 *
 * Returns: (transfer none) (nullable): its title
 */
const gchar *
lf_tutorials_get_name(
	LfTutorials *self,
	const gchar *id
);

/**
 * lf_tutorials_get_trigger:
 * @self: an #LfTutorials
 * @id: a tutorial id
 *
 * Returns: (transfer none) (nullable): what shows it, in words ("the
 *   inventory opens")
 */
const gchar *
lf_tutorials_get_trigger(
	LfTutorials *self,
	const gchar *id
);

/**
 * lf_tutorials_get_page_count:
 * @self: an #LfTutorials
 * @id: a tutorial id
 *
 * Returns: its pages, 0 for an unknown id
 */
guint
lf_tutorials_get_page_count(
	LfTutorials *self,
	const gchar *id
);

/**
 * lf_tutorials_get_page:
 * @self: an #LfTutorials
 * @id: a tutorial id
 * @page: a page index
 *
 * Returns: (transfer none) (nullable): the page's text
 */
const gchar *
lf_tutorials_get_page(
	LfTutorials *self,
	const gchar *id,
	guint        page
);

/**
 * lf_tutorials_get_page_target:
 * @self: an #LfTutorials
 * @id: a tutorial id
 * @page: a page index
 *
 * G7: the global name of the UI frame a page talks about (a libregnum
 * highlight step before its text step); the popup outlines it while the
 * page shows.
 *
 * Returns: (transfer none) (nullable): the frame's name, %NULL for a
 *   page that points at nothing
 */
const gchar *
lf_tutorials_get_page_target(
	LfTutorials *self,
	const gchar *id,
	guint        page
);

/**
 * lf_tutorials_is_seen:
 * @self: an #LfTutorials
 * @id: a tutorial id
 *
 * Returns: %TRUE when the profile saw it
 */
gboolean
lf_tutorials_is_seen(
	LfTutorials *self,
	const gchar *id
);

/**
 * lf_tutorials_set_seen:
 * @self: an #LfTutorials
 * @id: a tutorial id
 * @seen: seen or not
 *
 * Writes the seen file.
 *
 * Returns: %TRUE when @id is a tutorial
 */
gboolean
lf_tutorials_set_seen(
	LfTutorials *self,
	const gchar *id,
	gboolean     seen
);

/**
 * lf_tutorials_reset:
 * @self: an #LfTutorials
 *
 * Forgets every tutorial seen (they trigger again) and writes the file.
 */
void
lf_tutorials_reset(LfTutorials *self);

/**
 * lf_tutorials_is_enabled:
 * @self: an #LfTutorials
 *
 * Returns: %TRUE when tutorials trigger (`ui.tutorials` or the
 *   `ui.modern-hud` preset; %FALSE without a session)
 */
gboolean
lf_tutorials_is_enabled(LfTutorials *self);

/**
 * lf_tutorials_trigger:
 * @self: an #LfTutorials
 * @id: a tutorial id
 *
 * What the hooks call: @id becomes the pending tutorial when tutorials
 * are enabled, it was not seen and no other one is pending or shown.
 *
 * Returns: %TRUE when it became pending
 */
gboolean
lf_tutorials_trigger(
	LfTutorials *self,
	const gchar *id
);

/**
 * lf_tutorials_show:
 * @self: an #LfTutorials
 * @id: a tutorial id
 *
 * Makes @id pending whatever was seen or enabled (the Tutorials page).
 *
 * Returns: %TRUE when @id is a tutorial
 */
gboolean
lf_tutorials_show(
	LfTutorials *self,
	const gchar *id
);

/**
 * lf_tutorials_get_pending:
 * @self: an #LfTutorials
 *
 * Returns: (transfer none) (nullable): the tutorial waiting to be shown
 *   or shown now
 */
const gchar *
lf_tutorials_get_pending(LfTutorials *self);

/**
 * lf_tutorials_get_current_page:
 * @self: an #LfTutorials
 *
 * Returns: the pending tutorial's page shown
 */
guint
lf_tutorials_get_current_page(LfTutorials *self);

/**
 * lf_tutorials_next_page:
 * @self: an #LfTutorials
 *
 * Turns the pending tutorial's page; past its last page it closes
 * (lf_tutorials_close()).
 *
 * Returns: %TRUE while the tutorial still shows
 */
gboolean
lf_tutorials_next_page(LfTutorials *self);

/**
 * lf_tutorials_close:
 * @self: an #LfTutorials
 *
 * The pending tutorial was read: it is marked seen and nothing is
 * pending.
 */
void
lf_tutorials_close(LfTutorials *self);

/**
 * LfTutorials::pending:
 * @tutorials: the #LfTutorials
 * @id: the tutorial now pending
 *
 * A tutorial waits to be shown (the popup opens).
 */

G_END_DECLS

#endif /* LF_TUTORIALS_H */
