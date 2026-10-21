/*
 * lf-dramatic-death.c - a killing blow that waits until the body stops
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.2). Re-derived from the described behaviour of Dramatic
 * Deaths: the corpse waits until the knockback is spent and the body
 * has stopped, and a flyer falls first. No page of that mod was read
 * for this unit, and none of its code, numbers or art is used. The
 * bark and the body-fall clip are the game's own. A save during the
 * fall is the entity's existing health and dead flag (0 and false);
 * nothing new is written.
 */

#include "librefall.h"
#include "combat/lf-combat-private.h"

/* the in-memory mark of a deferred death; not part of the save */
typedef struct {
	GWeakRef killer;
	gboolean committing;
} DramaticDeath;

static GQuark
dramatic_quark(void)
{
	return g_quark_from_static_string("lf-dramatic-death");
}

static void
dramatic_free(gpointer data)
{
	DramaticDeath *state;

	state = (DramaticDeath *)data;
	g_weak_ref_clear(&state->killer);
	g_free(state);
}

static DramaticDeath *
dramatic_get(LfEntity *self)
{
	return (DramaticDeath *)g_object_get_qdata(G_OBJECT(self), dramatic_quark());
}

static LfSession *
session_of(LfEntity *self)
{
	LfEffectManager *effects;

	effects = lf_entity_get_effects(self);
	if (effects == NULL)
		return NULL;
	return lf_effect_manager_get_session(effects);
}

static gboolean
option_on(LfEntity *self)
{
	LfSession *session;
	LfConfig *config;
	gboolean on;

	session = session_of(self);
	if (session == NULL)
		return FALSE;
	config = lf_session_get_config(session);
	if (config == NULL)
		return FALSE;
	on = FALSE;
	g_object_get(config, "combat-dramatic-deaths", &on, NULL);
	return on;
}

/* the game's own clip for this enemy: its bark, else the body fall */
static void
play_death_sound(
	LfEntity  *self,
	LfSession *session
){
	const LfMobileEnemy *definition;
	gfloat position[3];
	gint clip;

	if (session == NULL)
		return;
	clip = LF_COMBAT_CLIP_BODY_FALL;
	if (LF_IS_ENEMY(self)) {
		definition = lf_enemy_get_definition(LF_ENEMY(self));
		if (definition != NULL && definition->bark_sound >= 0)
			clip = definition->bark_sound;
	}
	lf_entity_get_position(self, position);
	lf_session_play_sound(session, clip, position, 1.0f);
}

static DramaticDeath *
dramatic_ensure(LfEntity *self)
{
	DramaticDeath *state;

	state = dramatic_get(self);
	if (state != NULL)
		return state;
	state = g_new0(DramaticDeath, 1);
	g_weak_ref_init(&state->killer, NULL);
	g_object_set_qdata_full(G_OBJECT(self), dramatic_quark(), state, dramatic_free);
	return state;
}

gboolean
lf_dramatic_death_begin(
	LfEntity *self,
	LfEntity *killer
){
	DramaticDeath *state;
	LfSession *session;

	g_return_val_if_fail(LF_IS_ENTITY(self), FALSE);
	g_return_val_if_fail(killer == NULL || LF_IS_ENTITY(killer), FALSE);

	/* a player, or an enemy built without a brain, dies on the blow */
	if (!LF_IS_ENEMY(self) || lf_enemy_get_ai(LF_ENEMY(self)) == NULL)
		return FALSE;
	state = dramatic_get(self);
	if (state != NULL && state->committing)
		return FALSE;
	/* already waiting: do not play the bark again */
	if (state != NULL)
		return TRUE;
	if (!option_on(self))
		return FALSE;

	session = session_of(self);
	state = dramatic_ensure(self);
	g_weak_ref_set(&state->killer, killer);
	play_death_sound(self, session);
	return TRUE;
}

gboolean
lf_dramatic_death_is_pending(LfEntity *self)
{
	DramaticDeath *state;

	g_return_val_if_fail(LF_IS_ENTITY(self), FALSE);

	if (!LF_IS_ENEMY(self) || lf_entity_is_dead(self))
		return FALSE;
	if (lf_enemy_get_ai(LF_ENEMY(self)) == NULL)
		return FALSE;
	if (lf_entity_get_health(self) > 0)
		return FALSE;
	state = dramatic_get(self);
	if (state != NULL && state->committing)
		return FALSE;
	/* the mark, or a loaded fall (health 0, still alive) while the option is on */
	if (state != NULL)
		return TRUE;
	return option_on(self);
}

gboolean
lf_dramatic_death_ready(
	LfEntity *self,
	gboolean  body_stopped
){
	g_return_val_if_fail(LF_IS_ENTITY(self), FALSE);

	if (!lf_dramatic_death_is_pending(self))
		return FALSE;
	/* the option went off mid-fall: finish, or a 0-health enemy never dies */
	if (!option_on(self))
		return TRUE;
	return body_stopped;
}

void
lf_dramatic_death_commit(LfEntity *self)
{
	DramaticDeath *state;
	g_autoptr(LfEntity) killer = NULL;

	g_return_if_fail(LF_IS_ENTITY(self));

	if (lf_entity_is_dead(self))
		return;
	state = dramatic_ensure(self);
	state->committing = TRUE;
	killer = (LfEntity *)g_weak_ref_get(&state->killer);
	lf_entity_die(self, killer);
	/* the corpse keeps no mark; a later revive is an ordinary enemy */
	g_object_set_qdata(G_OBJECT(self), dramatic_quark(), NULL);
}
