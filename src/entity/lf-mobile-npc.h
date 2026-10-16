/*
 * lf-mobile-npc.h - a townsperson walking the city navigation grid
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.3 (m6-npcs), porting Daggerfall
 * Unity's MobilePersonNPC, MobilePersonMotor and MobilePersonBillboard
 * (walking, idling, the eight-direction billboard, fleeing guards;
 * MIT License, Copyright (C) 2009-2023 Daggerfall Workshop).  See
 * docs/entity/npcs.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MOBILE_NPC_H
#define LF_MOBILE_NPC_H

#include <glib-object.h>

#include "lf-types.h"
#include "entity/lf-npc.h"
#include "entity/lf-city-navigation.h"
#include "rules/lf-random.h"

G_BEGIN_DECLS

#define LF_TYPE_MOBILE_NPC (lf_mobile_npc_get_type())

G_DECLARE_FINAL_TYPE(LfMobileNpc, lf_mobile_npc, LF, MOBILE_NPC, GObject)

/**
 * LfMobileNpc:
 *
 * The walk of one townsperson: its #LfNpc (kind %LF_NPC_KIND_MOBILE),
 * the cell it walks from and to, its heading and walk animation phase.
 * #LfNpcManager spawns them around the player outside in towns by day
 * and removes those that wander out of range.
 */

/**
 * lf_mobile_npc_new:
 * @npc: the person (kind %LF_NPC_KIND_MOBILE)
 * @x: the start cell column
 * @y: the start cell row
 *
 * Returns: (transfer full): the walker, standing
 */
LfMobileNpc *
lf_mobile_npc_new(
	LfNpc *npc,
	gint   x,
	gint   y
);

/**
 * lf_mobile_npc_get_npc:
 * @self: an #LfMobileNpc
 *
 * Returns: (transfer none): the person
 */
LfNpc *
lf_mobile_npc_get_npc(LfMobileNpc *self);

/**
 * lf_mobile_npc_update:
 * @self: an #LfMobileNpc
 * @navigation: the town's grid
 * @random: the random source (next cell, idling)
 * @delta: seconds
 *
 * Walks towards the target cell, picks the next one on arrival
 * (MobilePersonMotor), and moves the person's position.
 */
void
lf_mobile_npc_update(
	LfMobileNpc      *self,
	LfCityNavigation *navigation,
	LfRandom         *random,
	gfloat            delta
);

/**
 * lf_mobile_npc_get_yaw:
 * @self: an #LfMobileNpc
 *
 * Returns: the heading in degrees (the billboard's view angle)
 */
gfloat
lf_mobile_npc_get_yaw(LfMobileNpc *self);

/**
 * lf_mobile_npc_is_walking:
 * @self: an #LfMobileNpc
 *
 * Returns: %TRUE while it walks (else it stands idle)
 */
gboolean
lf_mobile_npc_is_walking(LfMobileNpc *self);

G_END_DECLS

#endif /* LF_MOBILE_NPC_H */
