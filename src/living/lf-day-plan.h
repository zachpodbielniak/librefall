/*
 * lf-day-plan.h - what a townsperson does at each hour of the day
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.6 (the living world).  Pure laws, no state: a person's
 * role (from their service and building), their temper (a lark or a
 * night owl, a tavern-goer or not, all from a seed) and the hour give
 * what they do and therefore where they are.  The design follows
 * Daggerfall Online's living day (systems/livingWorld/dayPlan.js, MIT
 * License, Copyright (c) 2026 Lattymoy): the job sets the day, the
 * temper the rest; the tables are ours and much smaller.  Shopkeepers
 * work exactly their building's opening hours, so a schedule never
 * contradicts Daggerfall's open and closed shops.  NPC schedules are
 * derived, never saved.  See docs/living/day-plans.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DAY_PLAN_H
#define LF_DAY_PLAN_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_DAY_PLAN_BED_MODEL_FIRST:
 * The first ARCH3D bed model (41000 .. 41002 are Daggerfall's beds).
 */
#define LF_DAY_PLAN_BED_MODEL_FIRST (41000u)

/**
 * LF_DAY_PLAN_BED_MODEL_LAST:
 * The last ARCH3D bed model.
 */
#define LF_DAY_PLAN_BED_MODEL_LAST (41002u)

/**
 * LF_DAY_PLAN_MAX_PATRONS:
 * The most extra patrons a tavern holds at its busiest hour.
 */
#define LF_DAY_PLAN_MAX_PATRONS (6u)

/**
 * LfLivingRole:
 * @LF_LIVING_ROLE_COMMONER: a resident or a visitor (nick "commoner")
 * @LF_LIVING_ROLE_SHOPKEEPER: keeps a shop or a bank ("shopkeeper")
 * @LF_LIVING_ROLE_INNKEEPER: keeps a tavern ("innkeeper")
 * @LF_LIVING_ROLE_GUILD_MEMBER: a guild or order member ("guild-member")
 * @LF_LIVING_ROLE_PRIEST: serves a temple ("priest")
 * @LF_LIVING_ROLE_NOBLE: lives at court ("noble")
 * @LF_LIVING_ROLE_WATCH: one of the town watch ("watch")
 *
 * What sets a townsperson's day.
 */
typedef enum {
	LF_LIVING_ROLE_COMMONER,
	LF_LIVING_ROLE_SHOPKEEPER,
	LF_LIVING_ROLE_INNKEEPER,
	LF_LIVING_ROLE_GUILD_MEMBER,
	LF_LIVING_ROLE_PRIEST,
	LF_LIVING_ROLE_NOBLE,
	LF_LIVING_ROLE_WATCH
} LfLivingRole;

GType lf_living_role_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LIVING_ROLE (lf_living_role_get_type())

/**
 * LfLivingActivity:
 * @LF_LIVING_ACTIVITY_SLEEP: abed (nick "sleep")
 * @LF_LIVING_ACTIVITY_HOME: awake at home ("home")
 * @LF_LIVING_ACTIVITY_WORK: at work in their building ("work")
 * @LF_LIVING_ACTIVITY_ERRAND: out in the streets ("errand")
 * @LF_LIVING_ACTIVITY_TAVERN: at a tavern ("tavern")
 * @LF_LIVING_ACTIVITY_TEMPLE: at a temple ("temple")
 * @LF_LIVING_ACTIVITY_PATROL: on watch in the streets ("patrol")
 *
 * What a townsperson is doing.
 */
typedef enum {
	LF_LIVING_ACTIVITY_SLEEP,
	LF_LIVING_ACTIVITY_HOME,
	LF_LIVING_ACTIVITY_WORK,
	LF_LIVING_ACTIVITY_ERRAND,
	LF_LIVING_ACTIVITY_TAVERN,
	LF_LIVING_ACTIVITY_TEMPLE,
	LF_LIVING_ACTIVITY_PATROL
} LfLivingActivity;

GType lf_living_activity_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LIVING_ACTIVITY (lf_living_activity_get_type())

/**
 * LfLivingPresence:
 * @LF_LIVING_PRESENCE_AWAY: not in the building (nick "away")
 * @LF_LIVING_PRESENCE_PRESENT: there and awake ("present")
 * @LF_LIVING_PRESENCE_ASLEEP: there, abed ("asleep")
 *
 * Whether a person placed in a building is found there now.
 */
typedef enum {
	LF_LIVING_PRESENCE_AWAY,
	LF_LIVING_PRESENCE_PRESENT,
	LF_LIVING_PRESENCE_ASLEEP
} LfLivingPresence;

GType lf_living_presence_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LIVING_PRESENCE (lf_living_presence_get_type())

/**
 * lf_day_plan_role_for:
 * @service: the person's default service
 * @building_type: their building's #LfBuildingType value, -1 outside
 *
 * Returns: the role: the service's (merchant, bank, tavern, guild) and,
 *   for those who only talk, the building's (temple, palace), else a
 *   commoner
 */
LfLivingRole
lf_day_plan_role_for(
	LfNpcService service,
	gint         building_type
);

/**
 * lf_day_plan_get_wake_hour:
 * @role: the role
 * @seed: the person's seed (their load id's low bits)
 *
 * Returns: the hour they get up (larks at 5, most at 6 or 7, the
 *   innkeeper at 9)
 */
gint
lf_day_plan_get_wake_hour(
	LfLivingRole role,
	guint32      seed
);

/**
 * lf_day_plan_get_bed_hour:
 * @role: the role
 * @seed: the person's seed
 *
 * Returns: the hour they go to bed: 21 .. 23, the innkeeper 2 (past
 *   midnight)
 */
gint
lf_day_plan_get_bed_hour(
	LfLivingRole role,
	guint32      seed
);

/**
 * lf_day_plan_goes_to_tavern:
 * @seed: the person's seed
 *
 * Returns: %TRUE for the two in five who spend their evenings at a
 *   tavern
 */
gboolean
lf_day_plan_goes_to_tavern(guint32 seed);

/**
 * lf_day_plan_is_awake:
 * @role: the role
 * @hour: the hour, 0 .. 23
 * @seed: the person's seed
 *
 * Returns: %TRUE between the wake and the bed hour (the watch sleeps
 *   the eight hours after its shift)
 */
gboolean
lf_day_plan_is_awake(
	LfLivingRole role,
	gint         hour,
	guint32      seed
);

/**
 * lf_day_plan_get_activity:
 * @role: the role
 * @hour: the hour, 0 .. 23 (other values wrap)
 * @open_hour: their building's opening hour, -1 for the default 8
 * @close_hour: its closing hour (25: never closes)
 * @seed: the person's seed
 *
 * The day: shopkeepers and guild members work while their building is
 * open (8 .. 18 without hours; @open_hour equal to @close_hour: closed
 * all day), whatever their temper, so an open shop always has its
 * keeper; otherwise everyone sleeps from their bed to their wake hour;
 * innkeepers likewise keep their tavern (always, without hours),
 * priests keep the temple 6 .. 20, nobles stay at court, the watch
 * keeps one of three eight-hour shifts (6, 14 or 22 by seed) on patrol,
 * two commoners in three run errands 8 .. 17 (the rest keep the house); a tavern-goer spends 18 to bed at a
 * tavern, everyone else is home awake and abed asleep.
 *
 * Returns: the activity
 */
LfLivingActivity
lf_day_plan_get_activity(
	LfLivingRole role,
	gint         hour,
	gint         open_hour,
	gint         close_hour,
	guint32      seed
);

/**
 * lf_day_plan_is_residence:
 * @building_type: an #LfBuildingType value
 *
 * Returns: %TRUE for houses and palaces (where people sleep)
 */
gboolean
lf_day_plan_is_residence(gint building_type);

/**
 * lf_day_plan_get_presence:
 * @activity: what the person does now
 * @role: their role
 * @building_type: the building they were placed in
 *
 * Work, home, the temple for a temple and the tavern for a tavern keep
 * a person in their building; sleep keeps them there abed in a residence
 * or a tavern; anything else takes them out.
 *
 * Returns: whether they are found in the building
 */
LfLivingPresence
lf_day_plan_get_presence(
	LfLivingActivity activity,
	LfLivingRole     role,
	gint             building_type
);

/**
 * lf_day_plan_street_share:
 * @hour: the hour, 0 .. 23
 *
 * Returns: the share of a town's walkers out in the streets, 0 .. 1:
 *   none in the small hours, few at dawn, all from 9 to 17, fewer as
 *   the evening goes and the taverns fill
 */
gdouble
lf_day_plan_street_share(gint hour);

/**
 * lf_day_plan_tavern_patrons:
 * @hour: the hour, 0 .. 23
 * @seed: the tavern's seed (its building key)
 *
 * Returns: extra patrons in a tavern now, 0 .. %LF_DAY_PLAN_MAX_PATRONS:
 *   at most one in the morning, one or two at midday, three to six from
 *   18 to 23, one in the small hours
 */
guint
lf_day_plan_tavern_patrons(
	gint    hour,
	guint32 seed
);

/**
 * lf_day_plan_is_bed_model:
 * @model_id: an ARCH3D model id
 *
 * Returns: %TRUE for Daggerfall's beds (41000 .. 41002)
 */
gboolean
lf_day_plan_is_bed_model(guint32 model_id);

G_END_DECLS

#endif /* LF_DAY_PLAN_H */
