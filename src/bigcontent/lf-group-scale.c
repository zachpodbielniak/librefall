/*
 * lf-group-scale.c - how big content scales to the players who run it
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4.  See lf-group-scale.h and docs/bigcontent/scaling.org.
 */

#include "librefall.h"

#include <math.h>

/* a per-player step of the scale: @first for each of the first
 * LF_STEP_KNEE players past the first, @later for every other */
#define LF_STEP_KNEE (4)

static gdouble
group_step(
	guint   extra,
	gdouble first,
	gdouble later
){
	guint head;
	guint tail;

	/* the first four extra players (the party of five) count in full */
	head = MIN(extra, (guint)LF_STEP_KNEE);
	tail = extra - head;
	return 1.0 + first * (gdouble)head + later * (gdouble)tail;
}

void
lf_group_scale_compute(
	guint          party_size,
	gint           level,
	LfGroupScale  *out_scale
){
	gdouble level_health;
	gdouble level_damage;
	guint party;
	guint extra;

	g_return_if_fail(out_scale != NULL);

	/* 1. the party: at least one, at most a raid */
	party = CLAMP(party_size, 1u, (guint)LF_GROUP_SCALE_MAX_PARTY);
	extra = party - 1;

	/* 2. the level part is the Oblivion gates' rule for a party of one */
	lf_gates_scale(level, 1, &level_health, &level_damage);

	/* 3. every player past the first, with a smaller step after the
	 * fifth so a raid does not make foes that cannot be hit */
	out_scale->party_size = party;
	out_scale->health = level_health * group_step(extra, 0.60, 0.45);
	out_scale->damage = level_damage * group_step(extra, 0.10, 0.06);
	out_scale->foes = group_step(extra, 0.35, 0.20);
	out_scale->loot = group_step(extra, 0.25, 0.15);
}

guint
lf_group_scale_foe_count(
	guint                base,
	const LfGroupScale  *scale
){
	gdouble scaled;

	g_return_val_if_fail(scale != NULL, base);

	scaled = floor((gdouble)base * scale->foes + 0.5);
	return (guint)CLAMP(scaled, (gdouble)MIN(base, 256u), 256.0);
}

guint
lf_group_scale_tier_bonus(guint party_size)
{
	if (party_size >= 10)
		return 2;
	return party_size >= 5 ? 1 : 0;
}
