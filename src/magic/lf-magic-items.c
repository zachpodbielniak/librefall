/*
 * lf-magic-items.c - magic items and artifacts from MAGIC.DEF
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract stub: U5.5 (m5-items) implements it, following Daggerfall
 * Unity's ItemBuilder magic item and artifact creation (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"

/* M5 contract stub: U5.5 implements it */
LfItem *
lf_magic_items_create(
	LfMagicDef           *magic_def,
	guint                 index,
	LfItemTemplateTable  *templates,
	gint                  player_level,
	LfRandom             *random,
	GError              **error
){
	g_return_val_if_fail(LF_IS_MAGIC_DEF(magic_def), NULL);
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);
	(void)index;
	(void)player_level;

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "magic items are not implemented yet (M5 U5.5)");
	return NULL;
}

/* M5 contract stub: U5.5 implements it */
LfItem *
lf_magic_items_create_random(
	LfMagicDef           *magic_def,
	LfItemTemplateTable  *templates,
	gint                  player_level,
	LfRandom             *random,
	GError              **error
){
	g_return_val_if_fail(LF_IS_MAGIC_DEF(magic_def), NULL);
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);
	(void)player_level;

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "magic items are not implemented yet (M5 U5.5)");
	return NULL;
}

/* M5 contract stub: U5.5 implements it */
gint
lf_magic_items_find_artifact(
	LfMagicDef  *magic_def,
	const gchar *name
){
	g_return_val_if_fail(LF_IS_MAGIC_DEF(magic_def), -1);
	g_return_val_if_fail(name != NULL, -1);

	return -1;
}

/* M5 contract stub: U5.5 implements it */
guint
lf_magic_items_get_artifact_count(LfMagicDef *magic_def)
{
	g_return_val_if_fail(LF_IS_MAGIC_DEF(magic_def), 0);

	return 0;
}
