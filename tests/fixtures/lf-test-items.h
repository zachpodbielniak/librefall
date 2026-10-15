/*
 * lf-test-items.h - synthetic item templates and table data (U3.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The item tests build their template tables from synthetic templates
 * ("TestItem000" .. "TestItem287": no game text) and the shipped
 * data/tables/item-groups.yaml and loot.yaml, converted to GVariant by
 * the YAML mapping LfTables documents (mappings a{sv}, sequences av,
 * integers x, floats d, booleans b, strings s, null mv).  That keeps
 * the tests independent of the FALL.EXE reader and the table loader.
 */

#ifndef LF_TEST_ITEMS_H
#define LF_TEST_ITEMS_H

#include <librefall.h>

G_BEGIN_DECLS

/* the synthetic template count (FALL.EXE's) */
#define LF_TI_TEMPLATE_COUNT (288)

/* the synthetic name of template @index ("TestItem%03u"), static */
const gchar *
lf_ti_template_name(guint index);

/*
 * lf_ti_templates:
 * LF_TI_TEMPLATE_COUNT templates: weight (1 + index % 4 / 4) kg, 100
 * hit points, price 10 + index, ingredients 8 .. 77, variants for
 * armor and clothing pieces (cuirass 5, greaves 7, pauldrons 5,
 * gauntlets 2, boots 3, helm 4, clothing 3, the book 4), player
 * textures (index / 64 + 200, index % 64), world textures
 * (205, index % 64).  Free with lf_ti_templates_free().
 */
LfItemTemplate *
lf_ti_templates(void);

void
lf_ti_templates_free(LfItemTemplate *templates);

/* the `data` node of YAML @text as a GVariant (asserts on failure) */
GVariant *
lf_ti_yaml_data(const gchar *text);

/* the `data` node of data/tables/@name.yaml (asserts on failure) */
GVariant *
lf_ti_table_data(const gchar *name);

/* a template table over lf_ti_templates() and item-groups.yaml */
LfItemTemplateTable *
lf_ti_template_table(void);

/* a loot generator over @templates and loot.yaml */
LfLootGenerator *
lf_ti_loot_generator(LfItemTemplateTable *templates);

G_END_DECLS

#endif /* LF_TEST_ITEMS_H */
