/*
 * lf-harvest.h - harvestable crops (DET Harvestable Crops)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * pack-behaviours.  The crop flats DET Harvestable Crops names (its
 * DETHarvestableCrop components on the billboard prefabs
 * "<archive>_<record>") give an ingredient when the player activates
 * them in season, then grow back.  Re-derived from the pack's data and
 * the published description of the Harvestable Crops mod; no mod code
 * is read or run.  See docs/items/harvesting.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_HARVEST_H
#define LF_HARVEST_H

#include <glib-object.h>

#include "lf-types.h"
#include "world/lf-scene.h"

G_BEGIN_DECLS

/**
 * LF_HARVEST_SAVE_SECTION:
 *
 * Save section of the harvested crops (version 1): the crop flats picked
 * and the game second each grows back.  A save without it has nothing
 * harvested.
 */
#define LF_HARVEST_SAVE_SECTION "harvest"

/**
 * LF_HARVEST_REACH:
 *
 * How far (engine units, metres) the player reaches a crop: classic's
 * activation reach (128 Daggerfall units).
 */
#define LF_HARVEST_REACH (3.2f)

/**
 * LF_HARVEST_GROW_DAYS:
 *
 * Days a harvested crop takes to grow back when the pack's mod settings
 * do not say (the pack's own default, its "GrowDays" setting, is 10).
 */
#define LF_HARVEST_GROW_DAYS (10)

/**
 * LfHarvestOutcome:
 * @LF_HARVEST_OUTCOME_NOT_A_CROP: the flat is no harvestable crop
 * @LF_HARVEST_OUTCOME_HARVESTED: the ingredient went into the pack
 * @LF_HARVEST_OUTCOME_NOTHING: the roll failed: nothing of value, the
 *   crop is spent all the same
 * @LF_HARVEST_OUTCOME_OUT_OF_SEASON: the crop yields nothing in this
 *   season
 * @LF_HARVEST_OUTCOME_GROWING: harvested before and not grown back yet
 * @LF_HARVEST_OUTCOME_FORBIDDEN: a farm's crop and the region thinks ill
 *   of the player (the pack's NeedReputation)
 *
 * What activating a crop did.  The nicks are stable names.
 */
typedef enum {
	LF_HARVEST_OUTCOME_NOT_A_CROP,
	LF_HARVEST_OUTCOME_HARVESTED,
	LF_HARVEST_OUTCOME_NOTHING,
	LF_HARVEST_OUTCOME_OUT_OF_SEASON,
	LF_HARVEST_OUTCOME_GROWING,
	LF_HARVEST_OUTCOME_FORBIDDEN
} LfHarvestOutcome;

GType lf_harvest_outcome_get_type(void) G_GNUC_CONST;
#define LF_TYPE_HARVEST_OUTCOME (lf_harvest_outcome_get_type())

#define LF_TYPE_HARVEST (lf_harvest_get_type())

G_DECLARE_FINAL_TYPE(LfHarvest, lf_harvest, LF, HARVEST, GObject)

/**
 * LfHarvest:
 *
 * The harvest of a session: the crops the mounted packs name, read once
 * from their bundles (lf_harvest_get_crop_count()), the activate hook
 * (a ray onto a crop flat within %LF_HARVEST_REACH consumes the
 * activation), the crops picked (hidden until they grow back, the pack
 * having no picked picture) and the "harvest" save section.  Idle while
 * no mounted bundle names a crop.
 */

/**
 * lf_harvest_attach:
 * @session: a session whose gameplay objects exist
 *
 * Attaches the harvest (once), connects %LF_HOOK_ACTIVATE,
 * %LF_HOOK_POST_UPDATE and %LF_HOOK_NEW_GAME, and registers the
 * "harvest" save section.
 *
 * Returns: (transfer none): the session's harvest
 */
LfHarvest *
lf_harvest_attach(LfSession *session);

/**
 * lf_harvest_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the harvest, %NULL before attach
 */
LfHarvest *
lf_harvest_get_for_session(LfSession *session);

/**
 * lf_harvest_get_crop_count:
 * @self: an #LfHarvest
 *
 * The crop kinds of the mounted bundles (read at the first call, again
 * after lf_harvest_reload_crops()).
 *
 * Returns: how many flats are harvestable crops
 */
guint
lf_harvest_get_crop_count(LfHarvest *self);

/**
 * lf_harvest_get_item_count:
 * @self: an #LfHarvest
 *
 * pack-close: the mounted packs' own items (their ItemTemplates.json
 * ingredients, DET Harvestable Crops' Cherries .. Tomato) registered in
 * the session's item templates (lf_item_template_table_add_mod_item())
 * when the crops were read.
 *
 * Returns: how many are registered
 */
guint
lf_harvest_get_item_count(LfHarvest *self);

/**
 * lf_harvest_reload_crops:
 * @self: an #LfHarvest
 *
 * Forgets the crop kinds read, so the next use reads the mounted
 * bundles again (a pack mounted or unmounted).
 */
void
lf_harvest_reload_crops(LfHarvest *self);

/**
 * lf_harvest_is_crop:
 * @self: an #LfHarvest
 * @archive: a TEXTURE archive
 * @record: a record
 *
 * Returns: %TRUE when the flat @archive / @record is a harvestable crop
 */
gboolean
lf_harvest_is_crop(
	LfHarvest *self,
	guint      archive,
	guint      record
);

/**
 * lf_harvest_get_crop_seasons:
 * @self: an #LfHarvest
 * @archive: a TEXTURE archive
 * @record: a record
 *
 * Returns: the seasons the crop yields in, a bit per #LfWorldSeason
 *   (1 << season); 0 for no crop
 */
guint
lf_harvest_get_crop_seasons(
	LfHarvest *self,
	guint      archive,
	guint      record
);

/**
 * lf_harvest_get_grow_days:
 * @self: an #LfHarvest
 *
 * Returns: the days a picked crop takes to grow back (the pack's
 *   "GrowDays" setting, else %LF_HARVEST_GROW_DAYS)
 */
gint
lf_harvest_get_grow_days(LfHarvest *self);

/**
 * lf_harvest_flat:
 * @self: an #LfHarvest
 * @scene: a scene of the active space
 * @space: the scene's key ("exterior:X,Y" for a streamed map pixel,
 *   lf_world_get_space_key() otherwise)
 * @flat: a flat index of @scene
 * @out_amount: (out) (optional): how many ingredients were given
 *
 * Harvests the crop flat: out of season, growing, or forbidden it
 * refuses with a message; otherwise the player's Medical skill rolls
 * (always a success with the pack's AlwaysSuccesful) and the crop's
 * ingredient (its IngredientGroup's Daggerfall plant ingredient) goes
 * into the player's pack, or nothing of value; either way the crop is
 * picked: hidden until it grows back.  Posts the message.
 *
 * Returns: what happened
 */
LfHarvestOutcome
lf_harvest_flat(
	LfHarvest   *self,
	LfScene     *scene,
	const gchar *space,
	guint        flat,
	gint        *out_amount
);

/**
 * lf_harvest_activate:
 * @self: an #LfHarvest
 * @eye: (array fixed-size=3): ray origin
 * @direction: (array fixed-size=3): unit ray direction
 * @out_outcome: (out) (optional): what happened
 *
 * The nearest crop flat of the active space the ray passes within
 * %LF_HARVEST_REACH (in front of any wall) is harvested
 * (lf_harvest_flat()).
 *
 * Returns: %TRUE when the ray found a crop (the activation is taken)
 */
gboolean
lf_harvest_activate(
	LfHarvest        *self,
	const gfloat     *eye,
	const gfloat     *direction,
	LfHarvestOutcome *out_outcome
);

/**
 * lf_harvest_update:
 * @self: an #LfHarvest
 *
 * Crops whose time came grow back (shown again), and the scenes that
 * streamed in hide the crops picked there.  %LF_HOOK_POST_UPDATE calls
 * it; cheap when nothing is picked.
 */
void
lf_harvest_update(LfHarvest *self);

/**
 * lf_harvest_get_picked_count:
 * @self: an #LfHarvest
 *
 * Returns: the crops picked and not grown back
 */
guint
lf_harvest_get_picked_count(LfHarvest *self);

/**
 * lf_harvest_flat_key:
 * @scene: a scene
 * @space: the scene's key (as for lf_harvest_flat())
 * @flat: a flat index
 *
 * Returns: (transfer full) (nullable): the stable key of the flat
 *   ("exterior:X,Y|301.0@x,y,z", its scene position in centimetres), as
 *   the save stores it; %NULL for no flat
 */
gchar *
lf_harvest_flat_key(
	LfScene     *scene,
	const gchar *space,
	guint        flat
);

/**
 * lf_harvest_count_crops:
 * @self: an #LfHarvest
 * @scene: a scene
 *
 * Returns: the crop flats of @scene
 */
guint
lf_harvest_count_crops(
	LfHarvest *self,
	LfScene   *scene
);

G_END_DECLS

#endif /* LF_HARVEST_H */
