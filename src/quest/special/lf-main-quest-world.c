/*
 * lf-main-quest-world.c - the main quest's special quest items
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 U7.1 (m7-mainquest).  The quest world's item resources of the
 * classic groups Daggerfall Unity creates specially (Game/Questing/
 * Item.cs CreateItem, MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop): the artifacts the Daedra quests and the main quest give
 * (group 5, the group index is DFU's ArtifactsSubTypes value, created by
 * ItemBuilder.CreateItem(ItemGroups.Artifacts, ...)) and the random
 * regular magic items of the main quest's rewards (group 4,
 * ItemBuilder.CreateRegularMagicItem).  See lf-main-quest-private.h and
 * docs/quests/main-quest.org.
 */

#include "librefall.h"
#include "quest/special/lf-main-quest-private.h"

/* mixes the quest item into the session seed (splitmix64 constants) */
#define SEED_MIX_UID      G_GUINT64_CONSTANT(0x9e3779b97f4a7c15)
#define SEED_MIX_RESOURCE G_GUINT64_CONSTANT(0xbf58476d1ce4e5b9)

gboolean
lf_main_quest_is_special_item(const LfQuestResource *r)
{
	if (r == NULL || r->kind != LF_QUEST_RESOURCE_ITEM || r->item_kind != LF_QUEST_ITEM_ITEM)
		return FALSE;
	return r->item_group == (gint)LF_ITEM_GROUP_ARTIFACTS ||
	       r->item_group == (gint)LF_ITEM_GROUP_MAGIC_ITEMS;
}

LfItem *
lf_main_quest_make_item(
	LfSession              *session,
	const LfQuestResource  *r,
	guint64                 uid,
	guint                   resource,
	GError                **error
){
	g_autoptr(LfRandom) random = NULL;
	LfItemTemplateTable *templates;
	LfMagicDef *magic_def;
	LfPlayer *player;
	guint64 seed;
	gint level;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!lf_main_quest_is_special_item(r)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "main quest: %s is no special item",
		            r != NULL && r->name != NULL ? r->name : "?");
		return NULL;
	}
	templates = lf_session_get_item_templates(session);
	magic_def = lf_session_get_magic(session) != NULL
	                ? lf_magic_get_magic_def(lf_session_get_magic(session)) : NULL;
	if (templates == NULL || magic_def == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "main quest: item %s needs MAGIC.DEF and the item templates", r->name);
		return NULL;
	}

	/* --- one roll per quest item, the same at binding and giving --- */
	seed = (guint64)lf_session_get_seed(session) ^ (uid * SEED_MIX_UID) ^
	       (((guint64)resource + 1) * SEED_MIX_RESOURCE);
	random = lf_random_new(seed);
	player = lf_session_get_player(session);
	level = player != NULL ? lf_entity_get_level(LF_ENTITY(player)) : 1;

	/* --- an artifact: its template, whatever the level --- */
	if (r->item_group == (gint)LF_ITEM_GROUP_ARTIFACTS) {
		gint index;

		if (r->item_subgroup < 0 || r->item_subgroup >= LF_ARTIFACT_COUNT) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "main quest: item %s: %d is no artifact", r->name, r->item_subgroup);
			return NULL;
		}
		index = lf_artifacts_get_template_index(magic_def, (LfArtifact)r->item_subgroup);
		if (index < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "main quest: MAGIC.DEF has no template for artifact %d", r->item_subgroup);
			return NULL;
		}
		return lf_magic_items_create(magic_def, (guint)index, templates, level, random, error);
	}

	/* --- a regular magic item --- */
	return lf_magic_items_create_random(magic_def, templates, level, random, error);
}
