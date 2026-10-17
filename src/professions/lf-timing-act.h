/*
 * lf-timing-act.h - the timing act: strike while a sweeping marker is in the zone
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.1 (docs/professions/professions.org, "Timing acts").  A
 * small skill-timing minigame shared by crafting (the strike at the
 * station) and fishing (the reel at the bite): a marker sweeps a bar
 * back and forth; striking inside the zone is good, inside its centre
 * band perfect, outside it a miss.  Headless: the owner advances it and
 * the windows draw it from the getters.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TIMING_ACT_H
#define LF_TIMING_ACT_H

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * LfTimingGrade:
 * @LF_TIMING_GRADE_NONE: not struck yet (or a timing act was skipped)
 * @LF_TIMING_GRADE_MISS: struck outside the zone, or the act ran out
 * @LF_TIMING_GRADE_GOOD: struck inside the zone
 * @LF_TIMING_GRADE_PERFECT: struck inside the zone's centre band
 *
 * How a timing act went.  The nicks ("none", "miss", "good", "perfect")
 * are what scripts and hooks see.
 */
typedef enum {
	LF_TIMING_GRADE_NONE,
	LF_TIMING_GRADE_MISS,
	LF_TIMING_GRADE_GOOD,
	LF_TIMING_GRADE_PERFECT
} LfTimingGrade;

GType lf_timing_grade_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TIMING_GRADE (lf_timing_grade_get_type())

#define LF_TYPE_TIMING_ACT (lf_timing_act_get_type())
G_DECLARE_FINAL_TYPE(LfTimingAct, lf_timing_act, LF, TIMING_ACT, GObject)

/**
 * lf_timing_act_new:
 * @speed: sweeps of the whole bar per second (> 0)
 * @zone_start: where the zone begins, 0 .. 1
 * @zone_width: its width, 0 .. 1 - @zone_start
 * @perfect_width: the centre band's width, 0 .. @zone_width
 * @timeout: seconds before the act runs out (a miss), 0 for never
 *
 * The marker starts at 0 moving right and bounces at both ends.
 * Values out of range are clamped.
 *
 * Returns: (transfer full): the act
 */
LfTimingAct *
lf_timing_act_new(
	gdouble speed,
	gdouble zone_start,
	gdouble zone_width,
	gdouble perfect_width,
	gdouble timeout
);

/**
 * lf_timing_act_grade_at:
 * @position: a marker position, 0 .. 1
 * @zone_start: the zone's start
 * @zone_width: the zone's width
 * @perfect_width: the centre band's width
 *
 * The grade a strike at @position earns (the act's rule, for tests and
 * scripts that simulate).
 *
 * Returns: %LF_TIMING_GRADE_MISS, _GOOD or _PERFECT
 */
LfTimingGrade
lf_timing_act_grade_at(
	gdouble position,
	gdouble zone_start,
	gdouble zone_width,
	gdouble perfect_width
);

/**
 * lf_timing_act_update:
 * @self: an #LfTimingAct
 * @delta: seconds
 *
 * Moves the marker; past the timeout the act finishes as a miss.
 * Nothing moves once finished.
 */
void
lf_timing_act_update(
	LfTimingAct *self,
	gdouble      delta
);

/**
 * lf_timing_act_strike:
 * @self: an #LfTimingAct
 *
 * Strikes at the marker's position and finishes the act.  A finished
 * act keeps its grade.
 *
 * Returns: the grade
 */
LfTimingGrade
lf_timing_act_strike(LfTimingAct *self);

/**
 * lf_timing_act_get_position:
 * @self: an #LfTimingAct
 *
 * Returns: the marker, 0 .. 1
 */
gdouble
lf_timing_act_get_position(LfTimingAct *self);

/**
 * lf_timing_act_get_zone:
 * @self: an #LfTimingAct
 * @out_start: (out) (optional): the zone's start
 * @out_width: (out) (optional): its width
 * @out_perfect: (out) (optional): the centre band's width
 */
void
lf_timing_act_get_zone(
	LfTimingAct *self,
	gdouble     *out_start,
	gdouble     *out_width,
	gdouble     *out_perfect
);

/**
 * lf_timing_act_get_elapsed:
 * @self: an #LfTimingAct
 *
 * Returns: seconds since the act began
 */
gdouble
lf_timing_act_get_elapsed(LfTimingAct *self);

/**
 * lf_timing_act_get_timeout:
 * @self: an #LfTimingAct
 *
 * Returns: the timeout in seconds, 0 for none
 */
gdouble
lf_timing_act_get_timeout(LfTimingAct *self);

/**
 * lf_timing_act_is_finished:
 * @self: an #LfTimingAct
 *
 * Returns: %TRUE once struck or run out
 */
gboolean
lf_timing_act_is_finished(LfTimingAct *self);

/**
 * lf_timing_act_get_grade:
 * @self: an #LfTimingAct
 *
 * Returns: the grade, %LF_TIMING_GRADE_NONE while running
 */
LfTimingGrade
lf_timing_act_get_grade(LfTimingAct *self);

G_END_DECLS

#endif /* LF_TIMING_ACT_H */
