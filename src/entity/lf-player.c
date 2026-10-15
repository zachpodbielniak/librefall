/*
 * lf-player.c - the player character
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.3's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

struct _LfPlayer {
	LfEntity  parent_instance;

	gboolean  god_mode;
	gboolean  weapon_ready;
};

G_DEFINE_FINAL_TYPE(LfPlayer, lf_player, LF_TYPE_ENTITY)

static void
lf_player_class_init(LfPlayerClass *klass)
{
	(void)klass;
}

static void
lf_player_init(LfPlayer *self)
{
	self->god_mode = FALSE;
	self->weapon_ready = FALSE;
}

/*
 * lf_player_new:
 * Implemented by the contract (the session always has a player): kind,
 * name, career, load id, team; level 1 with 25 health until U3.3 rolls
 * health and applies the career.
 */
LfPlayer *
lf_player_new(
	const gchar *name,
	LfCareer    *career
){
	LfPlayer *self;

	self = (LfPlayer *)g_object_new(LF_TYPE_PLAYER, "kind", LF_ENTITY_KIND_PLAYER, NULL);
	lf_entity_set_name(LF_ENTITY(self), name);
	lf_entity_set_career(LF_ENTITY(self), career);
	lf_entity_set_load_id(LF_ENTITY(self), LF_ENTITY_PLAYER_LOAD_ID);
	lf_entity_set_team(LF_ENTITY(self), LF_MOBILE_TEAM_PLAYER_ALLY);
	lf_entity_set_max_health(LF_ENTITY(self), 25);
	lf_entity_set_health(LF_ENTITY(self), 25);
	return self;
}

/*
 * lf_player_new_quick:
 * Contract stand-in: a plain lf_player_new(); U3.3 adds the quick-start
 * rules (attributes, skills, health, gold, starting gear).
 */
LfPlayer *
lf_player_new_quick(
	const gchar         *name,
	LfCareer            *career,
	LfItemTemplateTable *templates,
	LfRandom            *random
){
	(void)templates;
	(void)random;
	return lf_player_new(name, career);
}

gboolean
lf_player_get_god_mode(LfPlayer *self)
{
	g_return_val_if_fail(LF_IS_PLAYER(self), FALSE);

	return self->god_mode;
}

void
lf_player_set_god_mode(
	LfPlayer *self,
	gboolean  god_mode
){
	g_return_if_fail(LF_IS_PLAYER(self));

	self->god_mode = god_mode;
}

gboolean
lf_player_is_weapon_ready(LfPlayer *self)
{
	g_return_val_if_fail(LF_IS_PLAYER(self), FALSE);

	return self->weapon_ready;
}

void
lf_player_set_weapon_ready(
	LfPlayer *self,
	gboolean  ready
){
	g_return_if_fail(LF_IS_PLAYER(self));

	self->weapon_ready = ready;
}

/* M3 contract stub: U3.3 implements it */
gboolean
lf_player_tally_skill(
	LfPlayer *self,
	LfSkill   skill,
	gint      amount,
	LfRandom *random
){
	g_return_val_if_fail(LF_IS_PLAYER(self), FALSE);
	(void)skill;
	(void)amount;
	(void)random;
	return FALSE;
}

/* M3 contract stub: U3.3 implements it */
gint
lf_player_get_skill_uses(
	LfPlayer *self,
	LfSkill   skill
){
	g_return_val_if_fail(LF_IS_PLAYER(self), 0);
	(void)skill;
	return 0;
}

/* M3 contract stub: U3.3 implements it */
gint
lf_player_get_level_up_skill_sum(LfPlayer *self)
{
	g_return_val_if_fail(LF_IS_PLAYER(self), 0);
	return 0;
}

/* M3 contract stub: U3.3 implements it */
gdouble
lf_player_get_encumbrance(LfPlayer *self)
{
	g_return_val_if_fail(LF_IS_PLAYER(self), 0.0);
	return 0.0;
}
