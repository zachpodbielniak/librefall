/*
 * lf-timing-act.c - the timing act (M13, U13.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The marker's position is a triangle wave of the elapsed time: phase
 * = elapsed x speed, position = phase mod 2 folded back into 0 .. 1.
 * Computing it from the elapsed time (not by stepping) keeps it exact
 * whatever the frame lengths.
 */

#include "librefall.h"

#include <math.h>

G_DEFINE_ENUM_TYPE(LfTimingGrade, lf_timing_grade,
	G_DEFINE_ENUM_VALUE(LF_TIMING_GRADE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_TIMING_GRADE_MISS, "miss"),
	G_DEFINE_ENUM_VALUE(LF_TIMING_GRADE_GOOD, "good"),
	G_DEFINE_ENUM_VALUE(LF_TIMING_GRADE_PERFECT, "perfect"))

struct _LfTimingAct {
	GObject        parent_instance;

	gdouble        speed;
	gdouble        zone_start;
	gdouble        zone_width;
	gdouble        perfect_width;
	gdouble        timeout;
	gdouble        elapsed;
	gdouble        position;
	gboolean       finished;
	LfTimingGrade  grade;
};

G_DEFINE_FINAL_TYPE(LfTimingAct, lf_timing_act, G_TYPE_OBJECT)

static void
lf_timing_act_class_init(LfTimingActClass *klass)
{
	(void)klass;
}

static void
lf_timing_act_init(LfTimingAct *self)
{
	self->speed = 1.0;
	self->grade = LF_TIMING_GRADE_NONE;
}

/* a finite value clamped to [lo, hi]; NaN becomes lo */
static gdouble
clamp_finite(
	gdouble value,
	gdouble lo,
	gdouble hi
){
	if (!isfinite(value) || value < lo)
		return lo;
	return value > hi ? hi : value;
}

LfTimingAct *
lf_timing_act_new(
	gdouble speed,
	gdouble zone_start,
	gdouble zone_width,
	gdouble perfect_width,
	gdouble timeout
){
	LfTimingAct *self;

	self = (LfTimingAct *)g_object_new(LF_TYPE_TIMING_ACT, NULL);
	self->speed = clamp_finite(speed, 0.01, 100.0);
	self->zone_start = clamp_finite(zone_start, 0.0, 1.0);
	self->zone_width = clamp_finite(zone_width, 0.0, 1.0 - self->zone_start);
	self->perfect_width = clamp_finite(perfect_width, 0.0, self->zone_width);
	self->timeout = clamp_finite(timeout, 0.0, 3600.0);
	return self;
}

LfTimingGrade
lf_timing_act_grade_at(
	gdouble position,
	gdouble zone_start,
	gdouble zone_width,
	gdouble perfect_width
){
	gdouble centre;

	if (!isfinite(position) || position < zone_start || position > zone_start + zone_width)
		return LF_TIMING_GRADE_MISS;
	centre = zone_start + zone_width / 2.0;
	if (fabs(position - centre) <= perfect_width / 2.0)
		return LF_TIMING_GRADE_PERFECT;
	return LF_TIMING_GRADE_GOOD;
}

void
lf_timing_act_update(
	LfTimingAct *self,
	gdouble      delta
){
	gdouble phase;

	g_return_if_fail(LF_IS_TIMING_ACT(self));

	if (self->finished || !isfinite(delta) || delta <= 0.0)
		return;
	self->elapsed += delta;
	if (self->timeout > 0.0 && self->elapsed >= self->timeout) {
		self->finished = TRUE;
		self->grade = LF_TIMING_GRADE_MISS;
		return;
	}
	/* a triangle wave: 0 -> 1 -> 0 every two sweeps */
	phase = fmod(self->elapsed * self->speed, 2.0);
	self->position = phase <= 1.0 ? phase : 2.0 - phase;
}

LfTimingGrade
lf_timing_act_strike(LfTimingAct *self)
{
	g_return_val_if_fail(LF_IS_TIMING_ACT(self), LF_TIMING_GRADE_NONE);

	if (self->finished)
		return self->grade;
	self->finished = TRUE;
	self->grade = lf_timing_act_grade_at(self->position, self->zone_start, self->zone_width,
	                                     self->perfect_width);
	return self->grade;
}

gdouble
lf_timing_act_get_position(LfTimingAct *self)
{
	g_return_val_if_fail(LF_IS_TIMING_ACT(self), 0.0);
	return self->position;
}

void
lf_timing_act_get_zone(
	LfTimingAct *self,
	gdouble     *out_start,
	gdouble     *out_width,
	gdouble     *out_perfect
){
	g_return_if_fail(LF_IS_TIMING_ACT(self));

	if (out_start != NULL)
		*out_start = self->zone_start;
	if (out_width != NULL)
		*out_width = self->zone_width;
	if (out_perfect != NULL)
		*out_perfect = self->perfect_width;
}

gdouble
lf_timing_act_get_elapsed(LfTimingAct *self)
{
	g_return_val_if_fail(LF_IS_TIMING_ACT(self), 0.0);
	return self->elapsed;
}

gdouble
lf_timing_act_get_timeout(LfTimingAct *self)
{
	g_return_val_if_fail(LF_IS_TIMING_ACT(self), 0.0);
	return self->timeout;
}

gboolean
lf_timing_act_is_finished(LfTimingAct *self)
{
	g_return_val_if_fail(LF_IS_TIMING_ACT(self), TRUE);
	return self->finished;
}

LfTimingGrade
lf_timing_act_get_grade(LfTimingAct *self)
{
	g_return_val_if_fail(LF_IS_TIMING_ACT(self), LF_TIMING_GRADE_NONE);
	return self->grade;
}
