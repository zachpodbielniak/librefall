/*
 * lf-family-line.h - the family line: heirs and the family tree
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.9, re-derived from the behaviour of Project Legacy (a
 * Daggerfall Unity mod): a character belongs to a family; when they die
 * (with activities.permadeath) or retire, an heir of the next generation
 * continues with part of their gold, their house (deeds) and one family
 * heirloom.  The family tree is account scope: it lives in the profile's
 * data directory (%LF_FAMILY_LINE_FILE_NAME), not in a save, so every
 * character of the account adds to the same tree.  This type is the tree
 * and its file; carrying an heir into the game is #LfActivities'.  See
 * docs/activities/family.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FAMILY_LINE_H
#define LF_FAMILY_LINE_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_FAMILY_LINE_FILE_NAME:
 * The account's family tree in the profile's data directory.
 */
#define LF_FAMILY_LINE_FILE_NAME "family-line.yaml"

/**
 * LfFamilyFate:
 * @LF_FAMILY_FATE_LIVING: still adventuring
 * @LF_FAMILY_FATE_DEAD: died
 * @LF_FAMILY_FATE_RETIRED: retired, handing on to an heir
 *
 * How a member's story stands.  Nicks "living", "dead", "retired".
 */
typedef enum {
	LF_FAMILY_FATE_LIVING,
	LF_FAMILY_FATE_DEAD,
	LF_FAMILY_FATE_RETIRED
} LfFamilyFate;

GType lf_family_fate_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FAMILY_FATE (lf_family_fate_get_type())

/**
 * LfFamilyMember:
 * @id: the member's id in the tree, from 1
 * @parent: the parent's id, 0 for a founder
 * @generation: 1 for a founder, the parent's + 1 for an heir
 * @name: the full name
 * @race: an #LfRace value
 * @gender: an #LfMobileGender value
 * @career: (nullable): the class's name
 * @level: the level reached
 * @gold: the gold held when the story ended (or last recorded)
 * @fate: living, dead or retired
 * @cause: (nullable): what ended it ("slain by a Giant", "retired")
 * @heirloom: (nullable): the heirloom handed on
 *
 * One person of the family tree.  Reference counted; the tree's own
 * records are handed out borrowed.
 */
typedef struct {
	/*< private >*/
	gint          ref_count;
	/*< public >*/
	guint         id;
	guint         parent;
	guint         generation;
	gchar        *name;
	gint          race;
	gint          gender;
	gchar        *career;
	gint          level;
	gint          gold;
	LfFamilyFate  fate;
	gchar        *cause;
	gchar        *heirloom;
} LfFamilyMember;

GType lf_family_member_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FAMILY_MEMBER (lf_family_member_get_type())

/**
 * lf_family_member_ref:
 * @self: a member
 *
 * Returns: (transfer full): @self
 */
LfFamilyMember *
lf_family_member_ref(LfFamilyMember *self);

/**
 * lf_family_member_unref:
 * @self: a member
 */
void
lf_family_member_unref(LfFamilyMember *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfFamilyMember, lf_family_member_unref)

/**
 * lf_family_member_get_surname:
 * @self: a member
 *
 * Returns: (transfer full): the last word of the name (the whole name
 *   when it is one word)
 */
gchar *
lf_family_member_get_surname(const LfFamilyMember *self);

#define LF_TYPE_FAMILY_LINE (lf_family_line_get_type())

G_DECLARE_FINAL_TYPE(LfFamilyLine, lf_family_line, LF, FAMILY_LINE, GObject)

/**
 * LfFamilyLine:
 *
 * The account's family tree.
 */

/**
 * lf_family_line_new:
 * @path: (nullable) (type filename): the tree's file, %NULL for none (a
 *   tree kept in memory only)
 *
 * Returns: (transfer full): an empty tree; lf_family_line_load() reads
 *   the file
 */
LfFamilyLine *
lf_family_line_new(const gchar *path);

/**
 * lf_family_line_get_path:
 * @self: an #LfFamilyLine
 *
 * Returns: (transfer none) (nullable) (type filename): the file
 */
const gchar *
lf_family_line_get_path(LfFamilyLine *self);

/**
 * lf_family_line_load:
 * @self: an #LfFamilyLine
 * @error: return location for a #GError
 *
 * Reads the file; a missing file is an empty tree.  A malformed file
 * (%LF_ERROR_INVALID_DATA) or one of another version
 * (%LF_ERROR_UNKNOWN_VERSION) leaves the tree as it was.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_family_line_load(
	LfFamilyLine  *self,
	GError       **error
);

/**
 * lf_family_line_save:
 * @self: an #LfFamilyLine
 * @error: return location for a #GError
 *
 * Writes the file (its directory is created).  Without a path it does
 * nothing and succeeds.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_family_line_save(
	LfFamilyLine  *self,
	GError       **error
);

/**
 * lf_family_line_get_members:
 * @self: an #LfFamilyLine
 *
 * Returns: (transfer none) (element-type LfFamilyMember): every member,
 *   oldest first
 */
GPtrArray *
lf_family_line_get_members(LfFamilyLine *self);

/**
 * lf_family_line_get_member:
 * @self: an #LfFamilyLine
 * @id: a member id
 *
 * Returns: (transfer none) (nullable): the member
 */
LfFamilyMember *
lf_family_line_get_member(
	LfFamilyLine *self,
	guint         id
);

/**
 * lf_family_line_find_living:
 * @self: an #LfFamilyLine
 * @name: a full name
 *
 * Returns: (transfer none) (nullable): the living member of that name
 *   (the newest when several)
 */
LfFamilyMember *
lf_family_line_find_living(
	LfFamilyLine *self,
	const gchar  *name
);

/**
 * lf_family_line_record:
 * @self: an #LfFamilyLine
 * @name: the character's full name
 * @race: an #LfRace value
 * @gender: an #LfMobileGender value
 * @career: (nullable): the class's name
 * @level: the level
 * @gold: the gold held
 *
 * Keeps a playing character in the tree: the living member of @name is
 * brought up to date, or a new founder (generation 1) is added.
 *
 * Returns: (transfer none): the member
 */
LfFamilyMember *
lf_family_line_record(
	LfFamilyLine *self,
	const gchar  *name,
	gint          race,
	gint          gender,
	const gchar  *career,
	gint          level,
	gint          gold
);

/**
 * lf_family_line_end:
 * @self: an #LfFamilyLine
 * @id: a living member
 * @fate: %LF_FAMILY_FATE_DEAD or %LF_FAMILY_FATE_RETIRED
 * @cause: (nullable): what ended the story
 * @gold: the gold held at the end
 * @heirloom: (nullable): the heirloom handed on
 * @error: return location for a #GError
 *
 * Ends a member's story.  Refused (%LF_ERROR_NOT_ALLOWED) for a member
 * that is not living, %LF_ERROR_NOT_FOUND for an unknown id,
 * %LF_ERROR_INVALID_DATA for %LF_FAMILY_FATE_LIVING.
 *
 * Returns: %TRUE when ended
 */
gboolean
lf_family_line_end(
	LfFamilyLine  *self,
	guint          id,
	LfFamilyFate   fate,
	const gchar   *cause,
	gint           gold,
	const gchar   *heirloom,
	GError       **error
);

/**
 * lf_family_line_make_heir:
 * @self: an #LfFamilyLine
 * @parent: an ended member (dead or retired)
 * @seed: the random seed of the heir's name and gender
 * @gold: the gold the heir inherits
 * @error: return location for a #GError
 *
 * Adds the next generation: a living member, child of @parent, with a
 * new first name and the parent's surname, the parent's race and class,
 * level 1 and @gold.  A parent may have one heir; refused
 * (%LF_ERROR_NOT_ALLOWED) for a living parent or one with an heir
 * already, %LF_ERROR_NOT_FOUND for an unknown id.
 *
 * Returns: (transfer none) (nullable): the heir
 */
LfFamilyMember *
lf_family_line_make_heir(
	LfFamilyLine  *self,
	guint          parent,
	guint64        seed,
	gint           gold,
	GError       **error
);

/**
 * lf_family_line_get_heir:
 * @self: an #LfFamilyLine
 * @parent: a member id
 *
 * Returns: (transfer none) (nullable): the member's heir
 */
LfFamilyMember *
lf_family_line_get_heir(
	LfFamilyLine *self,
	guint         parent
);

/**
 * lf_family_line_describe:
 * @self: an #LfFamilyLine
 * @member: a member of the tree
 *
 * Returns: (transfer full): one line for the tree: indented by
 *   generation, "Elwen Ashford, Spellsword, level 9 - died: slain by a
 *   Giant"
 */
gchar *
lf_family_line_describe(
	LfFamilyLine         *self,
	const LfFamilyMember *member
);

G_END_DECLS

#endif /* LF_FAMILY_LINE_H */
