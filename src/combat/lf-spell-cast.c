/*
 * lf-spell-cast.c - casting: animation, release, missiles, areas
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0): the object and its missile list are real; the cast
 * animation, the release by target type, touch targets and drawing are
 * stubs ("M5 contract stub: U5.3 implements it", following Daggerfall
 * Unity's FPSSpellCasting.cs, EntityEffectManager's release handling and
 * DaggerfallMissile.cs, MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop).  While lf_spell_cast_begin() reports
 * LF_ERROR_NOT_IMPLEMENTED the effect manager releases spells itself.
 */

#include "librefall.h"

struct _LfSpellCast {
	GObject    parent_instance;

	LfSession *session;    /* weak */
	GPtrArray *missiles;   /* LfMissile, owned */
};

G_DEFINE_FINAL_TYPE(LfSpellCast, lf_spell_cast, G_TYPE_OBJECT)

static void
lf_spell_cast_dispose(GObject *object)
{
	LfSpellCast *self;

	self = LF_SPELL_CAST(object);
	g_ptr_array_set_size(self->missiles, 0);
	g_clear_weak_pointer(&self->session);
	G_OBJECT_CLASS(lf_spell_cast_parent_class)->dispose(object);
}

static void
lf_spell_cast_finalize(GObject *object)
{
	g_ptr_array_unref(LF_SPELL_CAST(object)->missiles);
	G_OBJECT_CLASS(lf_spell_cast_parent_class)->finalize(object);
}

static void
lf_spell_cast_class_init(LfSpellCastClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_spell_cast_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_spell_cast_finalize;
}

static void
lf_spell_cast_init(LfSpellCast *self)
{
	self->missiles = g_ptr_array_new_with_free_func(g_object_unref);
}

LfSpellCast *
lf_spell_cast_new(LfSession *session)
{
	LfSpellCast *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfSpellCast *)g_object_new(LF_TYPE_SPELL_CAST, NULL);
	g_set_weak_pointer(&self->session, session);
	return self;
}

/* M5 contract stub: U5.3 implements it */
gboolean
lf_spell_cast_begin(
	LfSpellCast     *self,
	LfEntity        *caster,
	LfEffectBundle  *bundle,
	GError         **error
){
	g_return_val_if_fail(LF_IS_SPELL_CAST(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(caster), FALSE);
	g_return_val_if_fail(LF_IS_EFFECT_BUNDLE(bundle), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "spell casting is not implemented yet (M5 U5.3)");
	return FALSE;
}

/* M5 contract stub: U5.3 implements it (caster only and touch only) */
void
lf_spell_cast_release(
	LfSpellCast    *self,
	LfEntity       *caster,
	LfEffectBundle *bundle
){
	g_return_if_fail(LF_IS_SPELL_CAST(self));
	g_return_if_fail(LF_IS_ENTITY(caster));
	g_return_if_fail(LF_IS_EFFECT_BUNDLE(bundle));

	lf_effect_manager_release_spell(lf_entity_get_effects(caster), NULL);
}

/* M5 contract stub: U5.3 implements it */
LfEntity *
lf_spell_cast_find_touch_target(
	LfSpellCast *self,
	LfEntity    *caster
){
	g_return_val_if_fail(LF_IS_SPELL_CAST(self), NULL);
	g_return_val_if_fail(LF_IS_ENTITY(caster), NULL);

	return NULL;
}

/* M5 contract stub: U5.3 implements the animation; missiles step here */
void
lf_spell_cast_update(
	LfSpellCast *self,
	gdouble      delta
){
	guint i;

	g_return_if_fail(LF_IS_SPELL_CAST(self));

	for (i = 0; i < self->missiles->len; i++)
		lf_missile_step(LF_MISSILE(g_ptr_array_index(self->missiles, i)), self->session,
		                (gfloat)delta);
	i = 0;
	while (i < self->missiles->len) {
		if (lf_missile_is_finished(LF_MISSILE(g_ptr_array_index(self->missiles, i))))
			g_ptr_array_remove_index(self->missiles, i);
		else
			i++;
	}
}

/* M5 contract stub: U5.3 implements it */
gboolean
lf_spell_cast_is_casting(LfSpellCast *self)
{
	g_return_val_if_fail(LF_IS_SPELL_CAST(self), FALSE);

	return FALSE;
}

/* M5 contract stub: U5.3 implements it */
gint
lf_spell_cast_get_frame(LfSpellCast *self)
{
	g_return_val_if_fail(LF_IS_SPELL_CAST(self), -1);

	return -1;
}

guint
lf_spell_cast_get_missile_count(LfSpellCast *self)
{
	g_return_val_if_fail(LF_IS_SPELL_CAST(self), 0);

	return self->missiles->len;
}

LfMissile *
lf_spell_cast_get_missile(
	LfSpellCast *self,
	guint        index
){
	g_return_val_if_fail(LF_IS_SPELL_CAST(self), NULL);

	if (index >= self->missiles->len)
		return NULL;
	return LF_MISSILE(g_ptr_array_index(self->missiles, index));
}

void
lf_spell_cast_add_missile(
	LfSpellCast *self,
	LfMissile   *missile
){
	g_return_if_fail(LF_IS_SPELL_CAST(self));
	g_return_if_fail(LF_IS_MISSILE(missile));

	g_ptr_array_add(self->missiles, g_object_ref(missile));
}

void
lf_spell_cast_clear(LfSpellCast *self)
{
	g_return_if_fail(LF_IS_SPELL_CAST(self));

	g_ptr_array_set_size(self->missiles, 0);
}

void
lf_spell_cast_translate(
	LfSpellCast  *self,
	const gfloat *offset
){
	guint i;

	g_return_if_fail(LF_IS_SPELL_CAST(self));
	g_return_if_fail(offset != NULL);

	for (i = 0; i < self->missiles->len; i++)
		lf_missile_translate(LF_MISSILE(g_ptr_array_index(self->missiles, i)), offset);
}

/* M5 contract stub: U5.3 implements it */
void
lf_spell_cast_draw(
	LfSpellCast  *self,
	LfAssets     *assets,
	const gfloat *eye
){
	g_return_if_fail(LF_IS_SPELL_CAST(self));
	(void)assets;
	(void)eye;
}

/* M5 contract stub: U5.3 implements it */
void
lf_spell_cast_draw_hand(
	LfSpellCast *self,
	LfAssets    *assets,
	gint         screen_width,
	gint         screen_height
){
	g_return_if_fail(LF_IS_SPELL_CAST(self));
	(void)assets;
	(void)screen_width;
	(void)screen_height;
}

/* M5 contract stub: U5.3 implements it */
void
lf_spell_cast_release_gpu(LfSpellCast *self)
{
	g_return_if_fail(LF_IS_SPELL_CAST(self));
}
