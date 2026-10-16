/*
 * lf-scripted-effect.h - effects registered by scripts
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0), implemented by the contract.  The script side of
 * Daggerfall Unity's custom effect registration
 * (EntityEffectBroker.RegisterEffectTemplate for mods).  See
 * docs/magic/effects.org and docs/mods/scripting-api.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SCRIPTED_EFFECT_H
#define LF_SCRIPTED_EFFECT_H

#include <glib-object.h>

#include "lf-types.h"
#include "magic/lf-effect.h"

G_BEGIN_DECLS

#define LF_TYPE_SCRIPTED_EFFECT (lf_scripted_effect_get_type())

G_DECLARE_FINAL_TYPE(LfScriptedEffect, lf_scripted_effect, LF, SCRIPTED_EFFECT, LfEffect)

/**
 * LfScriptedEffect:
 *
 * An effect whose behaviour lives in a script: Lua, Python, JavaScript
 * or crispy C code calls lf.magic.register_effect() with the effect's
 * properties, then handles the hooks %LF_HOOK_EFFECT_STARTED,
 * %LF_HOOK_EFFECT_ROUND (fired by this type only, once per magic round
 * with the rolled magnitude) and %LF_HOOK_EFFECT_ENDED, filtering on the
 * "key" field.  The effect itself only counts its rounds.  Native and
 * GObject-introspected mods subclass #LfEffect instead.
 */

/**
 * lf_scripted_effect_new:
 * @props: the properties (copied; the key must be set)
 *
 * Returns: (transfer full): a template with @props
 */
LfEffect *
lf_scripted_effect_new(const LfEffectProperties *props);

G_END_DECLS

#endif /* LF_SCRIPTED_EFFECT_H */
