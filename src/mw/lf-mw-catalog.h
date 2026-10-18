/*
 * lf-mw-catalog.h - the typed Morrowind records of a load order: races,
 * body parts, armour, clothing and weapons by id
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MW_CATALOG_H
#define LF_MW_CATALOG_H

#include <glib-object.h>
#include "lf-types.h"
#include "mw/lf-mw-esm.h"
#include "mw/lf-mw-records.h"

G_BEGIN_DECLS

#define LF_TYPE_MW_CATALOG (lf_mw_catalog_get_type())

G_DECLARE_FINAL_TYPE(LfMwCatalog, lf_mw_catalog, LF, MW_CATALOG, GObject)

/**
 * LfMwCatalog:
 * The RACE, BODY, ARMO, CLOT and WEAP records of one or more plugins,
 * decoded once.  Plugins are added in load order: a later plugin's
 * record replaces an earlier one with the same id (any case), a deleted
 * record removes it.  Records that do not decode are skipped and
 * counted (lf_mw_catalog_get_skipped_count()).
 */

/**
 * lf_mw_catalog_new:
 * Returns: (transfer full): an empty catalog
 */
LfMwCatalog *
lf_mw_catalog_new(void);

/**
 * lf_mw_catalog_add_esm:
 * @self: an #LfMwCatalog
 * @esm: a plugin, after its masters
 *
 * Returns: the number of records taken from @esm
 */
guint
lf_mw_catalog_add_esm(
	LfMwCatalog *self,
	LfMwEsm     *esm
);

/**
 * lf_mw_catalog_get_skipped_count:
 * @self: an #LfMwCatalog
 * Returns: records that failed to decode so far
 */
guint
lf_mw_catalog_get_skipped_count(LfMwCatalog *self);

/**
 * lf_mw_catalog_get_race:
 * @self: an #LfMwCatalog
 * @id: a race id ("Dark Elf"), any case
 * Returns: (transfer none) (nullable): the race
 */
LfMwRace *
lf_mw_catalog_get_race(
	LfMwCatalog *self,
	const gchar *id
);

/**
 * lf_mw_catalog_get_body_part:
 * @self: an #LfMwCatalog
 * @id: a BODY id, any case
 * Returns: (transfer none) (nullable): the body part
 */
LfMwBodyPart *
lf_mw_catalog_get_body_part(
	LfMwCatalog *self,
	const gchar *id
);

/**
 * lf_mw_catalog_get_body_parts:
 * @self: an #LfMwCatalog
 * Returns: (transfer container) (element-type LfMwBodyPart): every body
 *   part, sorted by id (lower case)
 */
GPtrArray *
lf_mw_catalog_get_body_parts(LfMwCatalog *self);

/**
 * lf_mw_catalog_get_armor:
 * @self: an #LfMwCatalog
 * @id: an ARMO id, any case
 * Returns: (transfer none) (nullable): the armour
 */
LfMwArmor *
lf_mw_catalog_get_armor(
	LfMwCatalog *self,
	const gchar *id
);

/**
 * lf_mw_catalog_get_clothing:
 * @self: an #LfMwCatalog
 * @id: a CLOT id, any case
 * Returns: (transfer none) (nullable): the clothing
 */
LfMwClothing *
lf_mw_catalog_get_clothing(
	LfMwCatalog *self,
	const gchar *id
);

/**
 * lf_mw_catalog_get_weapon:
 * @self: an #LfMwCatalog
 * @id: a WEAP id, any case
 * Returns: (transfer none) (nullable): the weapon
 */
LfMwWeapon *
lf_mw_catalog_get_weapon(
	LfMwCatalog *self,
	const gchar *id
);

/**
 * lf_mw_catalog_count:
 * @self: an #LfMwCatalog
 * @type: "RACE", "BODY", "ARMO", "CLOT" or "WEAP"
 * Returns: the records of @type held
 */
guint
lf_mw_catalog_count(
	LfMwCatalog *self,
	const gchar *type
);

G_END_DECLS

#endif /* LF_MW_CATALOG_H */
