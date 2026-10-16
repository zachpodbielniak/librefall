/*
 * lf-incumbent-effect.h - effects that stack onto one incumbent instance
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0), implemented by the contract.  Ported from Daggerfall
 * Unity's IncumbentEffect.cs (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop).  See docs/magic/effects.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_INCUMBENT_EFFECT_H
#define LF_INCUMBENT_EFFECT_H

#include <glib-object.h>

#include "lf-types.h"
#include "magic/lf-effect.h"

G_BEGIN_DECLS

#define LF_TYPE_INCUMBENT_EFFECT (lf_incumbent_effect_get_type())

G_DECLARE_DERIVABLE_TYPE(LfIncumbentEffect, lf_incumbent_effect, LF, INCUMBENT_EFFECT, LfEffect)

/**
 * LfIncumbentEffectClass:
 * @parent_class: the parent class
 * @is_like_kind: %TRUE when @other is the same kind of effect as @self
 *   (the incumbent it would add to); the default compares the keys
 * @add_state: @self arrived while @incumbent runs: fold @self into it
 *   (e.g. add the rounds); the default adds @self's rounds to the
 *   incumbent's
 * @become_incumbent: @self is the first of its kind on the host; the
 *   default does nothing
 *
 * Virtual methods of #LfIncumbentEffect.
 */
struct _LfIncumbentEffectClass {
	LfEffectClass parent_class;

	gboolean (*is_like_kind)     (LfIncumbentEffect *self,
	                              LfIncumbentEffect *other);
	void     (*add_state)        (LfIncumbentEffect *self,
	                              LfIncumbentEffect *incumbent);
	void     (*become_incumbent) (LfIncumbentEffect *self);

	/*< private >*/
	gpointer padding[8];
};

/**
 * LfIncumbentEffect:
 *
 * An effect of which a host keeps a single running instance, the
 * incumbent (DFU `IncumbentEffect`: shields, spell absorption,
 * reflection, levitation, diseases, vampirism ...).  On start it looks
 * for an incumbent of a like kind in the host's bundles of the same
 * bundle type: none, and it becomes the incumbent; otherwise it adds its
 * state to that incumbent and the manager drops it.
 */

/**
 * lf_incumbent_effect_is_incumbent:
 * @self: an #LfIncumbentEffect
 *
 * Returns: %TRUE when @self is the running incumbent
 */
gboolean
lf_incumbent_effect_is_incumbent(LfIncumbentEffect *self);

/**
 * lf_incumbent_effect_resign:
 * @self: an #LfIncumbentEffect
 *
 * Gives up the incumbency (DFU `ResignAsIncumbent`): a later instance
 * of the kind becomes the incumbent.  For effect implementations.
 */
void
lf_incumbent_effect_resign(LfIncumbentEffect *self);

/**
 * lf_incumbent_effect_set_incumbent:
 * @self: an #LfIncumbentEffect
 * @incumbent: the flag
 *
 * Restores the flag (lf_effect_resume() reads it from saves).
 */
void
lf_incumbent_effect_set_incumbent(
	LfIncumbentEffect *self,
	gboolean           incumbent
);

/**
 * lf_incumbent_effect_is_like_kind:
 * @self: an #LfIncumbentEffect
 * @other: another
 *
 * Returns: the is_like_kind virtual method
 */
gboolean
lf_incumbent_effect_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
);

G_END_DECLS

#endif /* LF_INCUMBENT_EFFECT_H */
