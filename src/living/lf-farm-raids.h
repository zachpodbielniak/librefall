/*
 * lf-farm-raids.h - a raid or a recruiting visit when the player enters a farm
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.3). living.farm-raids. The behaviour is re-derived; no mod
 * code, number or text is used. Town raids stay in LfLiving. See
 * docs/living/farm-raids.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FARM_RAIDS_H
#define LF_FARM_RAIDS_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_FARM_RAIDS_SAVE_SECTION:
 *
 * Save section for farms a raid destroyed. Version 1. Absent on an
 * older save, which is the classic state (no farm shut).
 */
#define LF_FARM_RAIDS_SAVE_SECTION "farms"

/**
 * LF_FARM_RAID_THIEF:
 *
 * Classic mobile id of the human bandit a farm visit uses.
 */
#define LF_FARM_RAID_THIEF (138)

/**
 * LF_FARM_RAID_ORC:
 *
 * Classic mobile id of an orc in a farm raid.
 */
#define LF_FARM_RAID_ORC (7)

/**
 * LF_FARM_RAID_GIANT:
 *
 * Classic mobile id of a giant in a farm raid.
 */
#define LF_FARM_RAID_GIANT (16)

/**
 * LfFarmVisitKind:
 * @LF_FARM_VISIT_NONE: no visit was rolled
 * @LF_FARM_VISIT_RECRUIT: a criminal was met by a bandit party that does not fight
 * @LF_FARM_VISIT_BANDITS: three hostile bandits
 * @LF_FARM_VISIT_ORCS: two hostile orcs
 * @LF_FARM_VISIT_GIANT: one hostile giant
 *
 * The last farm visit this object rolled. Not a #GEnum: scripts do not
 * name it.
 */
typedef enum {
	LF_FARM_VISIT_NONE = 0,
	LF_FARM_VISIT_RECRUIT,
	LF_FARM_VISIT_BANDITS,
	LF_FARM_VISIT_ORCS,
	LF_FARM_VISIT_GIANT
} LfFarmVisitKind;

#define LF_TYPE_FARM_RAIDS (lf_farm_raids_get_type())

G_DECLARE_FINAL_TYPE(LfFarmRaids, lf_farm_raids, LF, FARM_RAIDS, GObject)

/**
 * lf_farm_raids_attach:
 * @session: a session whose gameplay objects exist
 *
 * Attaches the farm-raid object (once) and registers the "farms" save
 * section. The option is read on each visit, so attaching while it is
 * off changes nothing until it is turned on.
 *
 * Returns: (transfer none): the session's object
 */
LfFarmRaids *
lf_farm_raids_attach(LfSession *session);

/**
 * lf_farm_raids_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the object, or %NULL before attach
 */
LfFarmRaids *
lf_farm_raids_get_for_session(LfSession *session);

/**
 * lf_farm_raids_ensure_catalog:
 * @config: the configuration
 * @tables: the game tables
 * @catalog: (inout): the session's catalog; created when farm raids are
 *   on and this is %NULL, left alone otherwise
 * @error: return location for a #GError
 *
 * A hermetic session has no MONSTER.BSA, so it would have no catalog
 * and no raid could spawn. Production already has one; this does not
 * replace it. The option off leaves a %NULL catalog %NULL.
 *
 * Returns: %TRUE, or %FALSE with @error when the catalog cannot be built
 */
gboolean
lf_farm_raids_ensure_catalog(
	LfConfig        *config,
	LfTables        *tables,
	LfEnemyCatalog **catalog,
	GError         **error
);

/**
 * lf_farm_raids_begin:
 * @self: a farm-raid object
 * @region: the region name (no colon; it is part of the save key)
 * @region_index: the region index the hook used for legal reputation
 * @x: map pixel x
 * @y: map pixel y
 * @criminal: %TRUE when the player's legal reputation in the region is negative
 * @defend_roll: 0 bandits, 1 orcs, 2 a giant; ignored for a criminal
 * @expansion_member: %TRUE to put an expansion newcomer in the last slot
 *   of a hostile raid, when that id is in the catalog
 *
 * The location-enter hook calls this for a farm. The option off does
 * nothing. A farm already destroyed is entered (its doors stay shut)
 * and no party is rolled. A criminal meets three bandits who are not
 * hostile. Anyone else defends against the roll. Losing (the player
 * leaves, or dies, while a hostile member still lives) shuts the farm.
 *
 * Returns: %TRUE when a party was rolled
 */
gboolean
lf_farm_raids_begin(
	LfFarmRaids *self,
	const gchar *region,
	gint         region_index,
	gint         x,
	gint         y,
	gboolean     criminal,
	gint         defend_roll,
	gboolean     expansion_member
);

/**
 * lf_farm_raids_is_destroyed:
 * @self: a farm-raid object
 * @region: the region name
 * @x: map pixel x
 * @y: map pixel y
 *
 * Returns: %TRUE when a lost raid shut this farm
 */
gboolean
lf_farm_raids_is_destroyed(
	LfFarmRaids *self,
	const gchar *region,
	gint         x,
	gint         y
);

/**
 * lf_farm_raids_get_last_kind:
 * @self: a farm-raid object
 *
 * Returns: the visit lf_farm_raids_begin() last rolled
 */
LfFarmVisitKind
lf_farm_raids_get_last_kind(LfFarmRaids *self);

/**
 * lf_farm_raids_get_member_count:
 * @self: a farm-raid object
 *
 * Returns: members of the open visit (0 after it is resolved)
 */
guint
lf_farm_raids_get_member_count(LfFarmRaids *self);

/**
 * lf_farm_raids_get_member:
 * @self: a farm-raid object
 * @index: an index below lf_farm_raids_get_member_count()
 *
 * Returns: that member's load id, or 0
 */
guint64
lf_farm_raids_get_member(
	LfFarmRaids *self,
	guint        index
);

/**
 * lf_farm_raids_save_state:
 * @self: a farm-raid object
 *
 * Returns: (transfer full): the "farms" section, version 1
 */
GVariant *
lf_farm_raids_save_state(LfFarmRaids *self);

/**
 * lf_farm_raids_restore_state:
 * @self: a farm-raid object
 * @state: a state from lf_farm_raids_save_state()
 * @error: return location for a #GError
 *
 * A missing "destroyed" key loads as no farms shut. A value of the
 * wrong type fails and leaves the previous set in place.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_farm_raids_restore_state(
	LfFarmRaids *self,
	GVariant    *state,
	GError     **error
);

G_END_DECLS

#endif /* LF_FARM_RAIDS_H */
