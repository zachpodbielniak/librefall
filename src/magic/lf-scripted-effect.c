/*
 * lf-scripted-effect.c - effects registered by scripts
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A template carries the properties a script registered; instances get
 * a copy (lf_effect_registry_instantiate() calls
 * lf_scripted_effect_new() with the template's properties).  The effect
 * counts its rounds like any other and reports each magic round through
 * %LF_HOOK_EFFECT_ROUND with a rolled magnitude, so scripts implement
 * the behaviour in hook handlers.
 */

#include "librefall.h"
#include "magic/lf-magic-private.h"

struct _LfScriptedEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfScriptedEffect, lf_scripted_effect, LF_TYPE_EFFECT)

/* the base round (one round less), then the script's turn */
static void
lf_scripted_effect_magic_round(LfEffect *effect)
{
	gint magnitude;

	LF_EFFECT_CLASS(lf_scripted_effect_parent_class)->magic_round(effect);
	magnitude = lf_effect_get_properties(effect)->support_magnitude
	            ? lf_effect_get_magnitude(effect) : -1;
	lf_effect_emit_hook_private(effect, LF_HOOK_EFFECT_ROUND, magnitude);
}

static void
lf_scripted_effect_class_init(LfScriptedEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->magic_round = lf_scripted_effect_magic_round;
}

static void
lf_scripted_effect_init(LfScriptedEffect *self)
{
	(void)self;
}

LfEffect *
lf_scripted_effect_new(const LfEffectProperties *props)
{
	LfEffect *self;

	g_return_val_if_fail(props != NULL, NULL);
	g_return_val_if_fail(props->key != NULL && props->key[0] != '\0', NULL);

	self = (LfEffect *)g_object_new(LF_TYPE_SCRIPTED_EFFECT, NULL);
	lf_effect_properties_copy_into(lf_effect_get_properties_mut(self), props);
	return self;
}
