/*
 * lf-mobile-npc.c - a townsperson walking the city navigation grid
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: the walker and its person are real, the
 * walk is a stub ("M6 contract stub: U6.3 implements it").  U6.3 ports
 * Daggerfall Unity's MobilePersonMotor here (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"

struct _LfMobileNpc {
	GObject  parent_instance;

	LfNpc   *npc;      /* owned */
	gint     cell[2];
	gfloat   yaw;
};

G_DEFINE_FINAL_TYPE(LfMobileNpc, lf_mobile_npc, G_TYPE_OBJECT)

static void
lf_mobile_npc_dispose(GObject *object)
{
	g_clear_object(&LF_MOBILE_NPC(object)->npc);
	G_OBJECT_CLASS(lf_mobile_npc_parent_class)->dispose(object);
}

static void
lf_mobile_npc_class_init(LfMobileNpcClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_mobile_npc_dispose;
}

static void
lf_mobile_npc_init(LfMobileNpc *self)
{
	(void)self;
}

LfMobileNpc *
lf_mobile_npc_new(
	LfNpc *npc,
	gint   x,
	gint   y
){
	LfMobileNpc *self;

	g_return_val_if_fail(LF_IS_NPC(npc), NULL);

	self = (LfMobileNpc *)g_object_new(LF_TYPE_MOBILE_NPC, NULL);
	self->npc = (LfNpc *)g_object_ref(npc);
	self->cell[0] = x;
	self->cell[1] = y;
	return self;
}

LfNpc *
lf_mobile_npc_get_npc(LfMobileNpc *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_NPC(self), NULL);

	return self->npc;
}

gfloat
lf_mobile_npc_get_yaw(LfMobileNpc *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_NPC(self), 0.0f);

	return self->yaw;
}

/* M6 contract stub: U6.3 implements it */
void
lf_mobile_npc_update(
	LfMobileNpc      *self,
	LfCityNavigation *navigation,
	LfRandom         *random,
	gfloat            delta
){
	g_return_if_fail(LF_IS_MOBILE_NPC(self));

	(void)navigation;
	(void)random;
	(void)delta;
}

/* M6 contract stub: U6.3 implements it */
gboolean
lf_mobile_npc_is_walking(LfMobileNpc *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_NPC(self), FALSE);

	return FALSE;
}
