/*
 * lf-magic-private.h - helpers shared by the magic framework sources
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  Used by the src/magic sources and the
 * effect files in src/magic/effects/.
 */

#ifndef LF_MAGIC_PRIVATE_H
#define LF_MAGIC_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* HUD messages of the effect system (DFU TextManager keys in brackets) */
#define LF_MAGIC_MSG_SAVE_VERSUS_SPELL  "Save versus spell made."    /* saveVersusSpellMade */
#define LF_MAGIC_MSG_EFFECT_FAILED      "Spell effect failed."       /* spellEffectFailed */
#define LF_MAGIC_MSG_ABSORBED           "Spell was absorbed."        /* spellAbsorbed */
#define LF_MAGIC_MSG_REFLECTED          "Spell was reflected."       /* spellReflected */
#define LF_MAGIC_MSG_RESISTED           "Spell was resisted."        /* spellResisted */
#define LF_MAGIC_MSG_NO_SPELL_POINTS    "You do not have the spell points." /* youDontHaveTheSpellPoints */
#define LF_MAGIC_MSG_SILENCED           "You are silenced."          /* youAreSilenced */

/*
 * lf_magic_fallback_random:
 * A process-wide random source seeded with 0, for effects and managers
 * without a session (unit tests, tools, templates).  (transfer none)
 */
G_GNUC_INTERNAL LfRandom *
lf_magic_fallback_random(void);

/* the random source of an effect: its manager's, else the fallback */
G_GNUC_INTERNAL LfRandom *
lf_effect_get_random_private(LfEffect *self);

/*
 * lf_live_bundle_set_caster_info_private:
 * Restores the caster record of a live bundle read from a save (the
 * caster itself may be unresolved: @caster NULL).
 */
G_GNUC_INTERNAL void
lf_live_bundle_set_caster_info_private(
	LfLiveBundle *self,
	LfEntity     *caster,
	gint          caster_kind,
	guint64       caster_load_id
);

/* the caster's LfEntityKind at assignment, -1 without a caster */
G_GNUC_INTERNAL gint
lf_live_bundle_get_caster_kind_private(LfLiveBundle *self);

/* the live bundle's effects array (transfer none) */
G_GNUC_INTERNAL GPtrArray *
lf_live_bundle_get_effects_private(LfLiveBundle *self);

/*
 * lf_effect_emit_hook_private:
 * Emits @point (effect-started, effect-ended, effect-round) for @effect
 * with the fields "key", "target-load-id", "target-kind" (nick),
 * "caster-load-id" (when there is a caster), "bundle" (the bundle name),
 * "bundle-type" (nick), "rounds" and, when @magnitude >= 0, "magnitude";
 * the host entity is the subject.  Nothing without a hook bus.
 */
G_GNUC_INTERNAL void
lf_effect_emit_hook_private(
	LfEffect    *effect,
	LfHookPoint  point,
	gint         magnitude
);

G_END_DECLS

#endif /* LF_MAGIC_PRIVATE_H */
