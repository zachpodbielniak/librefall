/*
 * lf-quest-session-world-town.c - quest persons, talk events and offers in towns
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton of the LfQuestSessionWorld extensions
 * (declared in lf-quest-session-world.h): stubs ("M6 contract stub:
 * U6.7 implements it").  U6.7 owns this file and lf-quest-session-world.c
 * and ports Daggerfall Unity's quest person and offer handling
 * (QuestMachine / Person / Place town binding, the questor click of
 * PlayerActivate; MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop).
 */

#include "librefall.h"

/* M6 contract stub: U6.7 implements it */
gboolean
lf_quest_session_world_npc_clicked(
	LfQuestSessionWorld *self,
	LfNpc               *npc
){
	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), FALSE);

	(void)npc;
	return FALSE;
}

/* M6 contract stub: U6.7 implements it */
LfNpc *
lf_quest_session_world_get_person(
	LfQuestSessionWorld *self,
	guint64              uid,
	guint                resource
){
	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), NULL);

	(void)uid;
	(void)resource;
	return NULL;
}

/* M6 contract stub: U6.7 implements it */
gchar *
lf_quest_session_world_get_offer(
	LfQuestSessionWorld  *self,
	LfNpc                *questor,
	GError              **error
){
	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	(void)questor;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_quest_session_world_get_offer: not implemented yet (U6.7)");
	return NULL;
}

/* M6 contract stub: U6.7 implements it */
guint64
lf_quest_session_world_accept_offer(
	LfQuestSessionWorld  *self,
	const gchar          *name,
	LfNpc                *questor,
	GError              **error
){
	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	(void)name;
	(void)questor;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_quest_session_world_accept_offer: not implemented yet (U6.7)");
	return 0;
}
