/*
 * lf-incumbent-effect.c - effects that stack onto one incumbent instance
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's IncumbentEffect.cs (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity).  DFU leaves IsLikeKind
 * and AddState abstract; librefall's defaults (same key, add the rounds)
 * fit most incumbent effects, which override them where DFU does more.
 */

#include "librefall.h"
#include "magic/lf-magic-private.h"

typedef struct {
	gboolean incumbent;
} LfIncumbentEffectPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(LfIncumbentEffect, lf_incumbent_effect, LF_TYPE_EFFECT)

static LfIncumbentEffectPrivate *
get_priv(LfIncumbentEffect *self)
{
	return (LfIncumbentEffectPrivate *)lf_incumbent_effect_get_instance_private(self);
}

/*
 * find_incumbent:
 * DFU FindIncumbent: a flagged incumbent of a like kind in a host bundle
 * of the same bundle type.  The bundle being assigned is not in the
 * manager yet, so the new effect never finds itself.
 */
static LfIncumbentEffect *
find_incumbent(
	LfIncumbentEffect *self,
	LfEffectManager   *manager
){
	LfLiveBundle *own;
	LfBundleType own_type;
	guint b;

	own = lf_effect_get_bundle(LF_EFFECT(self));
	own_type = own != NULL ? lf_live_bundle_get_bundle_type(own) : LF_BUNDLE_TYPE_NONE;
	for (b = 0; b < lf_effect_manager_get_bundle_count(manager); b++) {
		LfLiveBundle *bundle;
		guint e;

		bundle = lf_effect_manager_get_bundle(manager, b);
		if (bundle == own || lf_live_bundle_get_bundle_type(bundle) != own_type)
			continue;
		for (e = 0; e < lf_live_bundle_get_effect_count(bundle); e++) {
			LfEffect *effect;
			LfIncumbentEffect *other;

			effect = lf_live_bundle_get_effect(bundle, e);
			if (!LF_IS_INCUMBENT_EFFECT(effect) || effect == LF_EFFECT(self))
				continue;
			other = LF_INCUMBENT_EFFECT(effect);
			if (get_priv(other)->incumbent && lf_incumbent_effect_is_like_kind(other, self))
				return other;
		}
	}
	return NULL;
}

/* DFU Start + AttachHost */
static void
lf_incumbent_effect_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfIncumbentEffect *self;
	LfIncumbentEffect *incumbent;

	self = LF_INCUMBENT_EFFECT(effect);
	LF_EFFECT_CLASS(lf_incumbent_effect_parent_class)->start(effect, manager, caster);

	incumbent = find_incumbent(self, manager);
	if (incumbent == NULL) {
		get_priv(self)->incumbent = TRUE;
		LF_INCUMBENT_EFFECT_GET_CLASS(self)->become_incumbent(self);
	} else {
		get_priv(self)->incumbent = FALSE;
		LF_INCUMBENT_EFFECT_GET_CLASS(self)->add_state(self, incumbent);
	}
}

static void
lf_incumbent_effect_resume(
	LfEffect        *effect,
	GVariant        *state,
	LfEffectManager *manager,
	LfEntity        *caster
){
	gboolean flag;

	LF_EFFECT_CLASS(lf_incumbent_effect_parent_class)->resume(effect, state, manager, caster);
	if (state != NULL && g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) &&
	    g_variant_lookup(state, "incumbent", "b", &flag))
		get_priv(LF_INCUMBENT_EFFECT(effect))->incumbent = flag;
}

static gboolean
lf_incumbent_effect_real_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	return g_strcmp0(lf_effect_get_key(LF_EFFECT(self)), lf_effect_get_key(LF_EFFECT(other))) == 0;
}

static void
lf_incumbent_effect_real_add_state(
	LfIncumbentEffect *self,
	LfIncumbentEffect *incumbent
){
	lf_effect_set_rounds_remaining(LF_EFFECT(incumbent),
	                               lf_effect_get_rounds_remaining(LF_EFFECT(incumbent)) +
	                               lf_effect_get_rounds_remaining(LF_EFFECT(self)));
}

static void
lf_incumbent_effect_real_become_incumbent(LfIncumbentEffect *self)
{
	(void)self;
}

static void
lf_incumbent_effect_class_init(LfIncumbentEffectClass *klass)
{
	LfEffectClass *effect_class;

	effect_class = LF_EFFECT_CLASS(klass);
	effect_class->start = lf_incumbent_effect_start;
	effect_class->resume = lf_incumbent_effect_resume;
	klass->is_like_kind = lf_incumbent_effect_real_is_like_kind;
	klass->add_state = lf_incumbent_effect_real_add_state;
	klass->become_incumbent = lf_incumbent_effect_real_become_incumbent;
}

static void
lf_incumbent_effect_init(LfIncumbentEffect *self)
{
	get_priv(self)->incumbent = FALSE;
}

gboolean
lf_incumbent_effect_is_incumbent(LfIncumbentEffect *self)
{
	g_return_val_if_fail(LF_IS_INCUMBENT_EFFECT(self), FALSE);

	return get_priv(self)->incumbent;
}

void
lf_incumbent_effect_resign(LfIncumbentEffect *self)
{
	g_return_if_fail(LF_IS_INCUMBENT_EFFECT(self));

	get_priv(self)->incumbent = FALSE;
}

void
lf_incumbent_effect_set_incumbent(
	LfIncumbentEffect *self,
	gboolean           incumbent
){
	g_return_if_fail(LF_IS_INCUMBENT_EFFECT(self));

	get_priv(self)->incumbent = incumbent;
}

gboolean
lf_incumbent_effect_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	g_return_val_if_fail(LF_IS_INCUMBENT_EFFECT(self), FALSE);
	g_return_val_if_fail(LF_IS_INCUMBENT_EFFECT(other), FALSE);

	return LF_INCUMBENT_EFFECT_GET_CLASS(self)->is_like_kind(self, other);
}
