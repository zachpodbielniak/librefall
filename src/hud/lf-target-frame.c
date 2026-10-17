/*
 * lf-target-frame.c - which foe the target frame shows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  Two timers keep a target after the crosshair left it:
 * hit_left (restarted by every hit on it) and look_left (restarted
 * every update it is looked at); the target goes when both ran out, or
 * LF_TARGET_FRAME_DEAD_SECONDS after it died.
 */

#include "librefall.h"

struct _LfTargetFrame {
	GObject   parent_instance;

	GWeakRef  target;
	gboolean  looked;
	gdouble   hit_left;
	gdouble   look_left;
	gboolean  dead;
	gdouble   dead_left;
};

G_DEFINE_FINAL_TYPE(LfTargetFrame, lf_target_frame, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_target_frame_finalize(GObject *object)
{
	g_weak_ref_clear(&LF_TARGET_FRAME(object)->target);
	G_OBJECT_CLASS(lf_target_frame_parent_class)->finalize(object);
}

static void
lf_target_frame_class_init(LfTargetFrameClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_target_frame_finalize;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_target_frame_init(LfTargetFrame *self)
{
	g_weak_ref_init(&self->target, NULL);
}

LfTargetFrame *
lf_target_frame_new(void)
{
	return (LfTargetFrame *)g_object_new(LF_TYPE_TARGET_FRAME, NULL);
}

/* a new target (or none) with fresh timers */
static void
set_target(
	LfTargetFrame *self,
	LfEntity      *foe
){
	g_autoptr(LfEntity) old = NULL;

	old = (LfEntity *)g_weak_ref_get(&self->target);
	self->hit_left = 0.0;
	self->look_left = 0.0;
	self->looked = FALSE;
	self->dead = FALSE;
	self->dead_left = 0.0;
	g_weak_ref_set(&self->target, foe);
	if (old != foe)
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

void
lf_target_frame_note_hit(
	LfTargetFrame *self,
	LfEntity      *foe
){
	g_autoptr(LfEntity) target = NULL;

	g_return_if_fail(LF_IS_TARGET_FRAME(self));
	g_return_if_fail(LF_IS_ENTITY(foe));

	target = (LfEntity *)g_weak_ref_get(&self->target);
	/* a foe looked at keeps the frame; another hit then does not steal it */
	if (target != foe && target != NULL && self->looked && !self->dead)
		return;
	if (target != foe)
		set_target(self, foe);
	self->hit_left = LF_TARGET_FRAME_HIT_SECONDS;
}

void
lf_target_frame_update(
	LfTargetFrame *self,
	LfEntity      *looked_at,
	gdouble        delta
){
	g_autoptr(LfEntity) target = NULL;

	g_return_if_fail(LF_IS_TARGET_FRAME(self));
	g_return_if_fail(looked_at == NULL || LF_IS_ENTITY(looked_at));

	if (delta < 0.0)
		delta = 0.0;
	if (looked_at != NULL && lf_entity_is_dead(looked_at))
		looked_at = NULL;
	target = (LfEntity *)g_weak_ref_get(&self->target);

	/* --- a foe under the crosshair is the target at once --- */
	if (looked_at != NULL && looked_at != target) {
		set_target(self, looked_at);
		g_clear_object(&target);
		target = (LfEntity *)g_object_ref(looked_at);
	}
	if (target == NULL) {
		self->looked = FALSE;
		return;
	}

	/* --- a target that died stays a moment with an empty bar --- */
	if (lf_entity_is_dead(target)) {
		if (!self->dead) {
			self->dead = TRUE;
			self->dead_left = LF_TARGET_FRAME_DEAD_SECONDS;
			g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
		}
		self->looked = FALSE;
		self->dead_left -= delta;
		if (self->dead_left <= 0.0)
			set_target(self, NULL);
		return;
	}

	/* --- the timers --- */
	self->hit_left = MAX(self->hit_left - delta, 0.0);
	self->looked = looked_at == target;
	if (self->looked)
		self->look_left = LF_TARGET_FRAME_LOOK_SECONDS;
	else
		self->look_left = MAX(self->look_left - delta, 0.0);
	if (!self->looked && self->hit_left <= 0.0 && self->look_left <= 0.0)
		set_target(self, NULL);
}

LfEntity *
lf_target_frame_get_target(LfTargetFrame *self)
{
	LfEntity *target;

	g_return_val_if_fail(LF_IS_TARGET_FRAME(self), NULL);

	/* the session's entity manager keeps foes alive while they are shown */
	target = (LfEntity *)g_weak_ref_get(&self->target);
	if (target != NULL)
		g_object_unref(target);
	return target;
}

gfloat
lf_target_frame_get_health(LfTargetFrame *self)
{
	LfEntity *target;
	gint max;

	g_return_val_if_fail(LF_IS_TARGET_FRAME(self), 0.0f);

	target = lf_target_frame_get_target(self);
	if (target == NULL || self->dead)
		return 0.0f;
	max = lf_entity_get_max_health(target);
	if (max <= 0)
		return 0.0f;
	return CLAMP((gfloat)lf_entity_get_health(target) / (gfloat)max, 0.0f, 1.0f);
}

gboolean
lf_target_frame_is_looked_at(LfTargetFrame *self)
{
	g_return_val_if_fail(LF_IS_TARGET_FRAME(self), FALSE);
	return self->looked && lf_target_frame_get_target(self) != NULL;
}

void
lf_target_frame_clear(LfTargetFrame *self)
{
	g_return_if_fail(LF_IS_TARGET_FRAME(self));
	set_target(self, NULL);
}
