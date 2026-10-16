/*
 * lf-effect-bundle.c - spells, potions, diseases: bundles of effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's EffectEntry / EffectBundleSettings
 * (MagicAndEffectsStructs.cs), EntityEffectBundle.cs and
 * LiveEffectBundle.cs (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop, https://github.com/Interkarma/daggerfall-unity).
 *
 * Casters are weak pointers everywhere: a bundle never keeps an entity
 * alive.  Items are strong references (an equipped item's bundle lives
 * only while the item is equipped anyway).
 */

#include "librefall.h"
#include "magic/lf-magic-private.h"

#include <string.h>

/* ------------------------------------------------------------------ */
/* entries                                                             */

G_DEFINE_BOXED_TYPE(LfEffectEntry, lf_effect_entry, lf_effect_entry_copy, lf_effect_entry_free)

LfEffectEntry *
lf_effect_entry_new(
	const gchar            *key,
	const LfEffectSettings *settings
){
	LfEffectEntry *entry;

	g_return_val_if_fail(key != NULL, NULL);

	entry = g_new0(LfEffectEntry, 1);
	entry->key = g_strdup(key);
	if (settings != NULL)
		entry->settings = *settings;
	else
		lf_effect_settings_init_default(&entry->settings);
	return entry;
}

LfEffectEntry *
lf_effect_entry_copy(const LfEffectEntry *entry)
{
	LfEffectEntry *copy;

	g_return_val_if_fail(entry != NULL, NULL);

	copy = lf_effect_entry_new(entry->key, &entry->settings);
	if (entry->enchantment_param != NULL)
		copy->enchantment_param = lf_enchantment_param_copy(entry->enchantment_param);
	return copy;
}

void
lf_effect_entry_free(LfEffectEntry *entry)
{
	if (entry == NULL)
		return;
	g_free(entry->key);
	lf_enchantment_param_free(entry->enchantment_param);
	g_free(entry);
}

/* ------------------------------------------------------------------ */
/* bundle settings                                                     */

G_DEFINE_BOXED_TYPE(LfEffectBundleSettings, lf_effect_bundle_settings,
                    lf_effect_bundle_settings_ref, lf_effect_bundle_settings_unref)

LfEffectBundleSettings *
lf_effect_bundle_settings_new(
	LfBundleType     bundle_type,
	LfEffectTarget   target,
	LfEffectElement  element
){
	LfEffectBundleSettings *settings;

	settings = g_new0(LfEffectBundleSettings, 1);
	settings->ref_count = 1;
	settings->version = LF_EFFECT_BUNDLE_VERSION;
	settings->bundle_type = bundle_type;
	settings->target = target;
	settings->element = element;
	settings->standard_spell_index = -1;
	settings->effects = g_ptr_array_new_with_free_func((GDestroyNotify)lf_effect_entry_free);
	return settings;
}

LfEffectBundleSettings *
lf_effect_bundle_settings_ref(LfEffectBundleSettings *settings)
{
	g_return_val_if_fail(settings != NULL, NULL);

	g_atomic_int_inc(&settings->ref_count);
	return settings;
}

void
lf_effect_bundle_settings_unref(LfEffectBundleSettings *settings)
{
	if (settings == NULL)
		return;
	if (!g_atomic_int_dec_and_test(&settings->ref_count))
		return;
	g_free(settings->name);
	g_free(settings->icon_pack);
	g_free(settings->tag);
	g_ptr_array_unref(settings->effects);
	g_free(settings);
}

LfEffectBundleSettings *
lf_effect_bundle_settings_copy(const LfEffectBundleSettings *settings)
{
	LfEffectBundleSettings *copy;
	guint i;

	g_return_val_if_fail(settings != NULL, NULL);

	copy = lf_effect_bundle_settings_new(settings->bundle_type, settings->target,
	                                     settings->element);
	copy->version = settings->version;
	copy->runtime_flags = settings->runtime_flags;
	copy->name = g_strdup(settings->name);
	copy->icon_index = settings->icon_index;
	copy->icon_pack = g_strdup(settings->icon_pack);
	copy->minimum_casting_cost = settings->minimum_casting_cost;
	copy->no_casting_anims = settings->no_casting_anims;
	copy->tag = g_strdup(settings->tag);
	copy->standard_spell_index = settings->standard_spell_index;
	for (i = 0; i < settings->effects->len; i++)
		g_ptr_array_add(copy->effects,
		                lf_effect_entry_copy((const LfEffectEntry *)
		                                     g_ptr_array_index(settings->effects, i)));
	return copy;
}

void
lf_effect_bundle_settings_set_name(
	LfEffectBundleSettings *settings,
	const gchar            *name
){
	g_return_if_fail(settings != NULL);

	g_free(settings->name);
	settings->name = g_strdup(name);
}

LfEffectEntry *
lf_effect_bundle_settings_add_effect(
	LfEffectBundleSettings *settings,
	const gchar            *key,
	const LfEffectSettings *effect_settings
){
	LfEffectEntry *entry;

	g_return_val_if_fail(settings != NULL, NULL);
	g_return_val_if_fail(key != NULL, NULL);

	entry = lf_effect_entry_new(key, effect_settings);
	g_ptr_array_add(settings->effects, entry);
	return entry;
}

guint
lf_effect_bundle_settings_get_effect_count(const LfEffectBundleSettings *settings)
{
	g_return_val_if_fail(settings != NULL, 0);

	return settings->effects->len;
}

LfEffectEntry *
lf_effect_bundle_settings_get_effect(
	const LfEffectBundleSettings *settings,
	guint                         index
){
	g_return_val_if_fail(settings != NULL, NULL);

	if (index >= settings->effects->len)
		return NULL;
	return (LfEffectEntry *)g_ptr_array_index(settings->effects, index);
}

GVariant *
lf_effect_bundle_settings_save_state(const LfEffectBundleSettings *settings)
{
	GVariantBuilder builder;
	GVariantBuilder effects;
	guint i;

	g_return_val_if_fail(settings != NULL, NULL);

	g_variant_builder_init(&effects, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < settings->effects->len; i++) {
		const LfEffectEntry *entry;
		GVariantBuilder e;

		entry = (const LfEffectEntry *)g_ptr_array_index(settings->effects, i);
		g_variant_builder_init(&e, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&e, "{sv}", "key", g_variant_new_string(entry->key));
		g_variant_builder_add(&e, "{sv}", "settings",
		                      lf_effect_settings_to_variant(&entry->settings));
		if (entry->enchantment_param != NULL)
			g_variant_builder_add(&e, "{sv}", "param",
			                      g_variant_new("(is)", entry->enchantment_param->classic_param,
			                                    entry->enchantment_param->custom_param != NULL
			                                    ? entry->enchantment_param->custom_param : ""));
		g_variant_builder_add_value(&effects, g_variant_builder_end(&e));
	}

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_int32(settings->version));
	g_variant_builder_add(&builder, "{sv}", "type",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_BUNDLE_TYPE,
	                                                           (gint)settings->bundle_type)));
	g_variant_builder_add(&builder, "{sv}", "target",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_EFFECT_TARGET,
	                                                           (gint)settings->target)));
	g_variant_builder_add(&builder, "{sv}", "element",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_EFFECT_ELEMENT,
	                                                           (gint)settings->element)));
	g_variant_builder_add(&builder, "{sv}", "runtime-flags",
	                      g_variant_new_uint32(settings->runtime_flags));
	g_variant_builder_add(&builder, "{sv}", "name",
	                      g_variant_new_string(settings->name != NULL ? settings->name : ""));
	g_variant_builder_add(&builder, "{sv}", "icon", g_variant_new_int32(settings->icon_index));
	g_variant_builder_add(&builder, "{sv}", "icon-pack",
	                      g_variant_new_string(settings->icon_pack != NULL ? settings->icon_pack : ""));
	g_variant_builder_add(&builder, "{sv}", "minimum-cost",
	                      g_variant_new_boolean(settings->minimum_casting_cost));
	g_variant_builder_add(&builder, "{sv}", "no-anims",
	                      g_variant_new_boolean(settings->no_casting_anims));
	g_variant_builder_add(&builder, "{sv}", "tag",
	                      g_variant_new_string(settings->tag != NULL ? settings->tag : ""));
	g_variant_builder_add(&builder, "{sv}", "standard-spell",
	                      g_variant_new_int32(settings->standard_spell_index));
	g_variant_builder_add(&builder, "{sv}", "effects", g_variant_builder_end(&effects));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* reads a nick field into an enum value; FALSE with @error when bad */
static gboolean
state_nick(
	GVariant     *state,
	const gchar  *key,
	GType         type,
	gint         *out,
	GError      **error
){
	const gchar *nick;

	if (!g_variant_lookup(state, key, "&s", &nick) || !lf_enum_from_nick(type, nick, out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "bundle state: \"%s\" is missing or not a %s nick", key, g_type_name(type));
		return FALSE;
	}
	return TRUE;
}

/* an empty string field reads as NULL */
static gchar *
state_string(
	GVariant    *state,
	const gchar *key
){
	const gchar *value;

	if (!g_variant_lookup(state, key, "&s", &value) || value[0] == '\0')
		return NULL;
	return g_strdup(value);
}

/*
 * lf_effect_bundle_settings_new_from_state:
 * Everything is validated into a fresh record, which is only returned
 * when the whole state was good.
 */
LfEffectBundleSettings *
lf_effect_bundle_settings_new_from_state(
	GVariant  *state,
	GError   **error
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	g_autoptr(GVariant) effects = NULL;
	gint bundle_type;
	gint target;
	gint element;
	gint version;
	gsize i;

	g_return_val_if_fail(state != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "bundle state: expected a{sv}, got %s", g_variant_get_type_string(state));
		return NULL;
	}
	if (!g_variant_lookup(state, "version", "i", &version) || version < 1) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "bundle state: missing or unsupported version");
		return NULL;
	}
	if (!state_nick(state, "type", LF_TYPE_BUNDLE_TYPE, &bundle_type, error) ||
	    !state_nick(state, "target", LF_TYPE_EFFECT_TARGET, &target, error) ||
	    !state_nick(state, "element", LF_TYPE_EFFECT_ELEMENT, &element, error))
		return NULL;

	settings = lf_effect_bundle_settings_new((LfBundleType)bundle_type, (LfEffectTarget)target,
	                                         (LfEffectElement)element);
	settings->version = version;
	(void)g_variant_lookup(state, "runtime-flags", "u", &settings->runtime_flags);
	settings->name = state_string(state, "name");
	(void)g_variant_lookup(state, "icon", "i", &settings->icon_index);
	settings->icon_pack = state_string(state, "icon-pack");
	(void)g_variant_lookup(state, "minimum-cost", "b", &settings->minimum_casting_cost);
	(void)g_variant_lookup(state, "no-anims", "b", &settings->no_casting_anims);
	settings->tag = state_string(state, "tag");
	(void)g_variant_lookup(state, "standard-spell", "i", &settings->standard_spell_index);

	effects = g_variant_lookup_value(state, "effects", G_VARIANT_TYPE("aa{sv}"));
	if (effects == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "bundle state: no effects");
		return NULL;
	}
	for (i = 0; i < g_variant_n_children(effects); i++) {
		g_autoptr(GVariant) e = NULL;
		g_autoptr(GVariant) values = NULL;
		const gchar *key;
		LfEffectEntry *entry;
		gint classic_param;
		const gchar *custom_param;

		e = g_variant_get_child_value(effects, i);
		values = g_variant_lookup_value(e, "settings", NULL);
		if (!g_variant_lookup(e, "key", "&s", &key) || key[0] == '\0') {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "bundle state: effect %" G_GSIZE_FORMAT " has no key", i);
			return NULL;
		}
		entry = lf_effect_bundle_settings_add_effect(settings, key, NULL);
		if (!lf_effect_settings_from_variant(&entry->settings, values)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "bundle state: effect '%s' has bad settings", key);
			return NULL;
		}
		if (g_variant_lookup(e, "param", "(i&s)", &classic_param, &custom_param))
			entry->enchantment_param =
				lf_enchantment_param_new(classic_param,
				                         custom_param[0] != '\0' ? custom_param : NULL);
	}
	return (LfEffectBundleSettings *)g_steal_pointer(&settings);
}

/* ------------------------------------------------------------------ */
/* a bundle on its way                                                 */

struct _LfEffectBundle {
	GObject                 parent_instance;

	LfEffectBundleSettings *settings;        /* owned */
	LfEntity               *caster;          /* weak */
	LfItem                 *from_item;       /* owned, nullable */
	LfItem                 *cast_by_item;    /* owned, nullable */
	gint                    reflected;
};

G_DEFINE_FINAL_TYPE(LfEffectBundle, lf_effect_bundle, G_TYPE_OBJECT)

static void
lf_effect_bundle_dispose(GObject *object)
{
	LfEffectBundle *self;

	self = LF_EFFECT_BUNDLE(object);
	g_clear_weak_pointer(&self->caster);
	g_clear_object(&self->from_item);
	g_clear_object(&self->cast_by_item);
	G_OBJECT_CLASS(lf_effect_bundle_parent_class)->dispose(object);
}

static void
lf_effect_bundle_finalize(GObject *object)
{
	g_clear_pointer(&LF_EFFECT_BUNDLE(object)->settings, lf_effect_bundle_settings_unref);
	G_OBJECT_CLASS(lf_effect_bundle_parent_class)->finalize(object);
}

static void
lf_effect_bundle_class_init(LfEffectBundleClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_effect_bundle_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_effect_bundle_finalize;
}

static void
lf_effect_bundle_init(LfEffectBundle *self)
{
	(void)self;
}

LfEffectBundle *
lf_effect_bundle_new(
	LfEffectBundleSettings *settings,
	LfEntity               *caster
){
	LfEffectBundle *self;

	g_return_val_if_fail(settings != NULL, NULL);
	g_return_val_if_fail(caster == NULL || LF_IS_ENTITY(caster), NULL);

	self = (LfEffectBundle *)g_object_new(LF_TYPE_EFFECT_BUNDLE, NULL);
	self->settings = lf_effect_bundle_settings_ref(settings);
	g_set_weak_pointer(&self->caster, caster);
	return self;
}

LfEffectBundleSettings *
lf_effect_bundle_get_settings(LfEffectBundle *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_BUNDLE(self), NULL);

	return self->settings;
}

LfEntity *
lf_effect_bundle_get_caster(LfEffectBundle *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_BUNDLE(self), NULL);

	return self->caster;
}

void
lf_effect_bundle_set_caster(
	LfEffectBundle *self,
	LfEntity       *caster
){
	g_return_if_fail(LF_IS_EFFECT_BUNDLE(self));

	g_set_weak_pointer(&self->caster, caster);
}

LfItem *
lf_effect_bundle_get_from_equipped_item(LfEffectBundle *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_BUNDLE(self), NULL);

	return self->from_item;
}

void
lf_effect_bundle_set_from_equipped_item(
	LfEffectBundle *self,
	LfItem         *item
){
	g_return_if_fail(LF_IS_EFFECT_BUNDLE(self));

	g_set_object(&self->from_item, item);
}

LfItem *
lf_effect_bundle_get_cast_by_item(LfEffectBundle *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_BUNDLE(self), NULL);

	return self->cast_by_item;
}

void
lf_effect_bundle_set_cast_by_item(
	LfEffectBundle *self,
	LfItem         *item
){
	g_return_if_fail(LF_IS_EFFECT_BUNDLE(self));

	g_set_object(&self->cast_by_item, item);
}

gint
lf_effect_bundle_get_reflected_count(LfEffectBundle *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_BUNDLE(self), 0);

	return self->reflected;
}

void
lf_effect_bundle_increment_reflected_count(LfEffectBundle *self)
{
	g_return_if_fail(LF_IS_EFFECT_BUNDLE(self));

	self->reflected++;
}

/* ------------------------------------------------------------------ */
/* a bundle on an entity                                               */

struct _LfLiveBundle {
	GObject          parent_instance;

	gint             version;
	LfBundleType     bundle_type;
	LfEffectTarget   target;
	LfEffectElement  element;
	guint            runtime_flags;
	gchar           *name;
	gint             icon_index;
	LfEntity        *caster;          /* weak */
	gint             caster_kind;     /* LfEntityKind, -1 none */
	guint64          caster_load_id;
	LfItem          *from_item;       /* owned, nullable */
	LfItem          *cast_by_item;    /* owned, nullable */
	GPtrArray       *effects;         /* LfEffect, owned */
};

G_DEFINE_FINAL_TYPE(LfLiveBundle, lf_live_bundle, G_TYPE_OBJECT)

/* the effects lose their back pointer before the array drops them */
static void
lf_live_bundle_dispose(GObject *object)
{
	LfLiveBundle *self;
	guint i;

	self = LF_LIVE_BUNDLE(object);
	for (i = 0; i < self->effects->len; i++)
		lf_effect_set_bundle(LF_EFFECT(g_ptr_array_index(self->effects, i)), NULL);
	g_ptr_array_set_size(self->effects, 0);
	g_clear_weak_pointer(&self->caster);
	g_clear_object(&self->from_item);
	g_clear_object(&self->cast_by_item);
	G_OBJECT_CLASS(lf_live_bundle_parent_class)->dispose(object);
}

static void
lf_live_bundle_finalize(GObject *object)
{
	LfLiveBundle *self;

	self = LF_LIVE_BUNDLE(object);
	g_free(self->name);
	g_ptr_array_unref(self->effects);
	G_OBJECT_CLASS(lf_live_bundle_parent_class)->finalize(object);
}

static void
lf_live_bundle_class_init(LfLiveBundleClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_live_bundle_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_live_bundle_finalize;
}

static void
lf_live_bundle_init(LfLiveBundle *self)
{
	self->effects = g_ptr_array_new_with_free_func(g_object_unref);
	self->caster_kind = -1;
}

LfLiveBundle *
lf_live_bundle_new(
	const LfEffectBundleSettings *settings,
	LfEntity                     *caster
){
	LfLiveBundle *self;

	g_return_val_if_fail(settings != NULL, NULL);
	g_return_val_if_fail(caster == NULL || LF_IS_ENTITY(caster), NULL);

	self = (LfLiveBundle *)g_object_new(LF_TYPE_LIVE_BUNDLE, NULL);
	self->version = settings->version;
	self->bundle_type = settings->bundle_type;
	self->target = settings->target;
	self->element = settings->element;
	self->runtime_flags = settings->runtime_flags;
	self->name = g_strdup(settings->name != NULL ? settings->name : "");
	self->icon_index = settings->icon_index;
	if (caster != NULL)
		lf_live_bundle_set_caster_info_private(self, caster, (gint)lf_entity_get_kind(caster),
		                                       lf_entity_get_load_id(caster));
	return self;
}

void
lf_live_bundle_set_caster_info_private(
	LfLiveBundle *self,
	LfEntity     *caster,
	gint          caster_kind,
	guint64       caster_load_id
){
	g_set_weak_pointer(&self->caster, caster);
	self->caster_kind = caster_kind;
	self->caster_load_id = caster_load_id;
}

gint
lf_live_bundle_get_caster_kind_private(LfLiveBundle *self)
{
	return self->caster_kind;
}

GPtrArray *
lf_live_bundle_get_effects_private(LfLiveBundle *self)
{
	return self->effects;
}

LfBundleType
lf_live_bundle_get_bundle_type(LfLiveBundle *self)
{
	g_return_val_if_fail(LF_IS_LIVE_BUNDLE(self), LF_BUNDLE_TYPE_NONE);

	return self->bundle_type;
}

LfEffectTarget
lf_live_bundle_get_target(LfLiveBundle *self)
{
	g_return_val_if_fail(LF_IS_LIVE_BUNDLE(self), LF_EFFECT_TARGET_NONE);

	return self->target;
}

LfEffectElement
lf_live_bundle_get_element(LfLiveBundle *self)
{
	g_return_val_if_fail(LF_IS_LIVE_BUNDLE(self), LF_EFFECT_ELEMENT_NONE);

	return self->element;
}

guint
lf_live_bundle_get_runtime_flags(LfLiveBundle *self)
{
	g_return_val_if_fail(LF_IS_LIVE_BUNDLE(self), 0);

	return self->runtime_flags;
}

const gchar *
lf_live_bundle_get_name(LfLiveBundle *self)
{
	g_return_val_if_fail(LF_IS_LIVE_BUNDLE(self), "");

	return self->name;
}

gint
lf_live_bundle_get_icon_index(LfLiveBundle *self)
{
	g_return_val_if_fail(LF_IS_LIVE_BUNDLE(self), 0);

	return self->icon_index;
}

LfEntity *
lf_live_bundle_get_caster(LfLiveBundle *self)
{
	g_return_val_if_fail(LF_IS_LIVE_BUNDLE(self), NULL);

	return self->caster;
}

guint64
lf_live_bundle_get_caster_load_id(LfLiveBundle *self)
{
	g_return_val_if_fail(LF_IS_LIVE_BUNDLE(self), 0);

	return self->caster_load_id;
}

LfItem *
lf_live_bundle_get_from_equipped_item(LfLiveBundle *self)
{
	g_return_val_if_fail(LF_IS_LIVE_BUNDLE(self), NULL);

	return self->from_item;
}

void
lf_live_bundle_set_from_equipped_item(
	LfLiveBundle *self,
	LfItem       *item
){
	g_return_if_fail(LF_IS_LIVE_BUNDLE(self));

	g_set_object(&self->from_item, item);
}

LfItem *
lf_live_bundle_get_cast_by_item(LfLiveBundle *self)
{
	g_return_val_if_fail(LF_IS_LIVE_BUNDLE(self), NULL);

	return self->cast_by_item;
}

void
lf_live_bundle_set_cast_by_item(
	LfLiveBundle *self,
	LfItem       *item
){
	g_return_if_fail(LF_IS_LIVE_BUNDLE(self));

	g_set_object(&self->cast_by_item, item);
}

guint
lf_live_bundle_get_effect_count(LfLiveBundle *self)
{
	g_return_val_if_fail(LF_IS_LIVE_BUNDLE(self), 0);

	return self->effects->len;
}

LfEffect *
lf_live_bundle_get_effect(
	LfLiveBundle *self,
	guint         index
){
	g_return_val_if_fail(LF_IS_LIVE_BUNDLE(self), NULL);

	if (index >= self->effects->len)
		return NULL;
	return LF_EFFECT(g_ptr_array_index(self->effects, index));
}

void
lf_live_bundle_add_effect(
	LfLiveBundle *self,
	LfEffect     *effect
){
	g_return_if_fail(LF_IS_LIVE_BUNDLE(self));
	g_return_if_fail(LF_IS_EFFECT(effect));

	lf_effect_set_bundle(effect, self);
	g_ptr_array_add(self->effects, g_object_ref(effect));
}

LfEffect *
lf_live_bundle_find_effect(
	LfLiveBundle *self,
	const gchar  *key
){
	guint i;

	g_return_val_if_fail(LF_IS_LIVE_BUNDLE(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	for (i = 0; i < self->effects->len; i++) {
		LfEffect *effect;

		effect = LF_EFFECT(g_ptr_array_index(self->effects, i));
		if (g_strcmp0(lf_effect_get_key(effect), key) == 0)
			return effect;
	}
	return NULL;
}
