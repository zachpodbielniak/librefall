/*
 * lf-spell-trap.c - spells cast by dungeon actions (spell traps)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 integration.  Port of Daggerfall Unity's DaggerfallAction.CastSpell
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): an RDB action of
 * kind 9 (cast-spell) whose index is a SPELLS.STD id.  Every trigger
 * takes 45.45 off the action's cooldown; when it reaches 0 the spell
 * goes and the cooldown is 1000 again:
 *
 *   - a caster-only spell becomes the player's ready spell for free;
 *   - any other spell flies at the player as a missile from 1 m above
 *     the object, with no caster (so it can hit the player); a touch
 *     spell is made single target at range.
 *
 * LfActionSystem runs no spell itself (it only emits action-triggered),
 * so this module listens to that hook on the session's bus.  The
 * cooldowns live per object load id for the session's lifetime.  See
 * docs/combat/spells.org.
 */

#include "librefall.h"
#include "combat/lf-casting-private.h"

#include <math.h>

/* the hook's closure: the session (weak) and the cooldowns */
typedef struct {
	GWeakRef    session;
	GHashTable *cooldowns;   /* load id (gint64 key) -> gfloat * */
} SpellTraps;

static void
spell_traps_free(gpointer data)
{
	SpellTraps *traps;

	traps = (SpellTraps *)data;
	g_weak_ref_clear(&traps->session);
	g_hash_table_unref(traps->cooldowns);
	g_free(traps);
}

/* DFU's cooldown: TRUE when this trigger casts */
static gboolean
cooldown_passed(
	SpellTraps *traps,
	gint64      load_id
){
	gfloat *cooldown;

	cooldown = (gfloat *)g_hash_table_lookup(traps->cooldowns, &load_id);
	if (cooldown == NULL) {
		gint64 *key;

		key = g_new(gint64, 1);
		*key = load_id;
		cooldown = g_new0(gfloat, 1);
		g_hash_table_insert(traps->cooldowns, key, cooldown);
	}
	*cooldown -= LF_SPELL_TRAP_COOLDOWN_STEP;
	if (*cooldown > 0.0f)
		return FALSE;
	*cooldown = LF_SPELL_TRAP_COOLDOWN;
	return TRUE;
}

/*
 * fire:
 * The missile leaves 1 m above the object towards the player's centre.
 */
static void
fire(
	LfSession              *session,
	LfPlayer               *player,
	LfEffectBundleSettings *settings,
	LfHookEvent            *event
){
	g_autoptr(LfEffectBundle) bundle = NULL;
	g_autoptr(LfMissile) missile = NULL;
	LfSpellCast *cast;
	gfloat origin[3];
	gfloat target[3];
	gfloat direction[3];
	gfloat length;

	cast = lf_session_get_spell_cast(session);
	if (cast == NULL)
		return;
	origin[0] = (gfloat)lf_hook_event_get_double(event, "x", 0.0);
	origin[1] = (gfloat)lf_hook_event_get_double(event, "y", 0.0) + LF_SPELL_TRAP_AIM_HEIGHT;
	origin[2] = (gfloat)lf_hook_event_get_double(event, "z", 0.0);
	lf_casting_entity_centre(LF_ENTITY(player), target);
	direction[0] = target[0] - origin[0];
	direction[1] = target[1] - origin[1];
	direction[2] = target[2] - origin[2];
	length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
	               direction[2] * direction[2]);
	if (length < 1e-4f)
		return;
	direction[0] /= length;
	direction[1] /= length;
	direction[2] /= length;

	if (settings->target == LF_EFFECT_TARGET_TOUCH)
		settings->target = LF_EFFECT_TARGET_SINGLE_AT_RANGE;
	bundle = lf_effect_bundle_new(settings, NULL);
	missile = lf_missile_new(bundle, NULL, origin, direction);
	lf_spell_cast_add_missile(cast, missile);
}

/* LF_HOOK_ACTION_TRIGGERED: a cast-spell link ran */
static gboolean
on_action_triggered(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	g_autoptr(GError) error = NULL;
	SpellTraps *traps;
	LfPlayer *player;
	LfMagic *magic;
	gint64 spell_id;

	traps = (SpellTraps *)user_data;
	if (g_strcmp0(lf_hook_event_get_string(event, "action"), "cast-spell") != 0)
		return FALSE;
	session = (LfSession *)g_weak_ref_get(&traps->session);
	if (session == NULL)
		return FALSE;
	player = lf_session_get_player(session);
	magic = lf_session_get_magic(session);
	if (player == NULL || magic == NULL || lf_entity_is_dead(LF_ENTITY(player)))
		return FALSE;
	if (!cooldown_passed(traps, lf_hook_event_get_int(event, "load-id", 0)))
		return FALSE;

	spell_id = lf_hook_event_get_int(event, "index", -1);
	settings = lf_effect_registry_classic_spell_settings(lf_magic_get_registry(magic),
	                                                     (gint)spell_id, &error);
	if (settings == NULL) {
		g_debug("spell trap: spell %" G_GINT64_FORMAT ": %s", spell_id, error->message);
		return FALSE;
	}
	if (settings->target == LF_EFFECT_TARGET_CASTER) {
		/* readied on the player for free */
		if (!lf_effect_manager_set_ready_spell(lf_entity_get_effects(LF_ENTITY(player)),
		                                       settings, TRUE, &error))
			g_debug("spell trap: spell %" G_GINT64_FORMAT ": %s", spell_id, error->message);
		return FALSE;
	}
	fire(session, player, settings, event);
	return FALSE;
}

void
lf_spell_trap_attach(LfSession *session)
{
	SpellTraps *traps;
	LfHookBus *hooks;

	g_return_if_fail(LF_IS_SESSION(session));

	hooks = lf_session_get_hooks(session);
	if (hooks == NULL)
		return;
	traps = g_new0(SpellTraps, 1);
	g_weak_ref_init(&traps->session, session);
	traps->cooldowns = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
	lf_hook_bus_connect_full(hooks, LF_HOOK_ACTION_TRIGGERED, "builtin", on_action_triggered,
	                         traps, spell_traps_free, 0);
}
