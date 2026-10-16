/*
 * lf-main-quest-private.h - the main quest's helpers for the quest world
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 U7.1 (m7-mainquest).  Not installed and not scanned.  What the
 * main quest blocks of lf-quest-session-world.c call: the special quest
 * items (artifacts, magic items) of src/quest/special/lf-main-quest-world.c.
 * Not G_GNUC_INTERNAL: the tests call them (as other private seams).
 * Tests include it after librefall.h.
 */

#ifndef LF_MAIN_QUEST_PRIVATE_H
#define LF_MAIN_QUEST_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_main_quest_is_special_item:
 * TRUE for item resources lf_main_quest_make_item() makes: classic item
 * group Artifacts (5, the group index is the LfArtifact) and Magic
 * items (4, a random regular magic item; Daggerfall Unity
 * Item.CreateItem).
 */
gboolean
lf_main_quest_is_special_item(const LfQuestResource *r);

/*
 * lf_main_quest_make_item:
 * The special item of a quest's item resource: the artifact (its
 * MAGIC.DEF template, identified) or a regular magic item for the
 * player's level.  The roll is seeded from the session seed, @uid and
 * @resource, so the item the quest names when it binds is the item it
 * gives later (Daggerfall Unity creates it once, when the quest
 * compiles) and the session's own rolls never move.  NULL with an
 * error without MAGIC.DEF or item templates, or for another resource.
 */
LfItem *
lf_main_quest_make_item(
	LfSession              *session,
	const LfQuestResource  *r,
	guint64                 uid,
	guint                   resource,
	GError                **error
);

G_END_DECLS

#endif /* LF_MAIN_QUEST_PRIVATE_H */
