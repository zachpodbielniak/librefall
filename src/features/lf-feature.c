/*
 * lf-feature.c - optional gameplay features and their registry
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every hook a feature connects while activating is owned by
 * "feature:<id>" (the bus default owner is set around activate), so
 * deactivation and failed activation remove them as a unit.
 */

#include "librefall.h"
#include "features/lf-feature-builtin-private.h"
#include "physics/lf-movement-feature-private.h"

typedef struct {
	gboolean active;
} LfFeaturePrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(LfFeature, lf_feature, G_TYPE_OBJECT)

static GArray *registry = NULL;   /* GType */
G_LOCK_DEFINE_STATIC(registry);

static void
lf_feature_class_init(LfFeatureClass *klass)
{
	klass->id = NULL;
	klass->description = NULL;
	klass->default_enabled = FALSE;
	klass->activate = NULL;
	klass->deactivate = NULL;
}

static void
lf_feature_init(LfFeature *self)
{
	(void)self;
}

const gchar *
lf_feature_get_id(LfFeature *self)
{
	g_return_val_if_fail(LF_IS_FEATURE(self), NULL);
	return LF_FEATURE_GET_CLASS(self)->id;
}

gboolean
lf_feature_is_active(LfFeature *self)
{
	LfFeaturePrivate *priv;

	g_return_val_if_fail(LF_IS_FEATURE(self), FALSE);
	priv = (LfFeaturePrivate *)lf_feature_get_instance_private(self);
	return priv->active;
}

const gchar *
lf_feature_get_option(
	LfFeature   *self,
	LfConfig    *config,
	const gchar *option,
	const gchar *default_value
){
	const gchar *value;

	g_return_val_if_fail(LF_IS_FEATURE(self), default_value);
	g_return_val_if_fail(LF_IS_CONFIG(config), default_value);

	value = lf_config_get_feature_option(config, lf_feature_get_id(self), option);
	return value != NULL ? value : default_value;
}

/* --- registry --- */

gboolean
lf_feature_registry_register(GType type)
{
	g_autoptr(GTypeClass) klass = NULL;
	const gchar *id;
	guint i;

	g_return_val_if_fail(g_type_is_a(type, LF_TYPE_FEATURE), FALSE);
	g_return_val_if_fail(!G_TYPE_IS_ABSTRACT(type), FALSE);

	klass = (GTypeClass *)g_type_class_ref(type);
	id = ((LfFeatureClass *)klass)->id;
	if (id == NULL) {
		g_critical("feature type %s has no id", g_type_name(type));
		return FALSE;
	}

	G_LOCK(registry);
	if (registry == NULL)
		registry = g_array_new(FALSE, FALSE, sizeof(GType));

	for (i = 0; i < registry->len; i++) {
		GType existing;
		g_autoptr(GTypeClass) other = NULL;

		existing = g_array_index(registry, GType, i);
		if (existing == type) {
			G_UNLOCK(registry);
			return TRUE;
		}
		other = (GTypeClass *)g_type_class_ref(existing);
		if (g_strcmp0(((LfFeatureClass *)other)->id, id) == 0) {
			G_UNLOCK(registry);
			g_warning("feature id '%s' is already registered by %s",
			          id, g_type_name(existing));
			return FALSE;
		}
	}

	g_array_append_val(registry, type);
	G_UNLOCK(registry);
	return TRUE;
}

GArray *
lf_feature_registry_list(void)
{
	GArray *copy;

	copy = g_array_new(FALSE, FALSE, sizeof(GType));
	G_LOCK(registry);
	if (registry != NULL)
		g_array_append_vals(copy, registry->data, registry->len);
	G_UNLOCK(registry);
	return copy;
}

void
lf_feature_registry_ensure_builtin(void)
{
	lf_feature_registry_register(LF_TYPE_FEATURE_THIRD_PERSON_BODY);
	lf_feature_registry_register(LF_TYPE_FEATURE_HUD);
	/* movement lane: interim wiring of LfMovement and LfWaterRenderer */
	lf_feature_registry_register(LF_TYPE_FEATURE_MOVEMENT);
}

gchar *
lf_feature_registry_describe(void)
{
	g_autoptr(GArray) types = NULL;
	GString *out;
	guint i;

	types = lf_feature_registry_list();
	out = g_string_new(NULL);
	for (i = 0; i < types->len; i++) {
		g_autoptr(GTypeClass) klass = NULL;
		LfFeatureClass *fc;

		klass = (GTypeClass *)g_type_class_ref(g_array_index(types, GType, i));
		fc = (LfFeatureClass *)klass;
		g_string_append_printf(out, "%-22s %-4s %s\n", fc->id,
		                       fc->default_enabled ? "on" : "off",
		                       fc->description != NULL ? fc->description : "");
	}
	return g_string_free(out, FALSE);
}

static gchar *
owner_for(const gchar *id)
{
	return g_strdup_printf("feature:%s", id);
}

GPtrArray *
lf_feature_activate_all(
	LfGame   *game,
	LfConfig *config
){
	g_autoptr(GArray) types = NULL;
	GPtrArray *active;
	LfHookBus *hooks;
	guint i;

	g_return_val_if_fail(LF_IS_GAME(game), NULL);
	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	/*
	 * The built-in features register lazily; without this a game would
	 * activate only externally registered types and never the built-ins
	 * (third-person body, hud).  Registration is idempotent.
	 */
	lf_feature_registry_ensure_builtin();

	hooks = lf_game_get_hooks(game);
	types = lf_feature_registry_list();
	active = g_ptr_array_new_with_free_func(g_object_unref);

	for (i = 0; i < types->len; i++) {
		g_autoptr(LfFeature) feature = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *owner = NULL;
		LfFeatureClass *fc;
		gboolean ok;

		feature = (LfFeature *)g_object_new(g_array_index(types, GType, i), NULL);
		fc = LF_FEATURE_GET_CLASS(feature);
		if (!lf_config_feature_is_enabled(config, fc->id, fc->default_enabled))
			continue;

		owner = owner_for(fc->id);
		lf_hook_bus_set_default_owner(hooks, owner);
		ok = fc->activate == NULL || fc->activate(feature, game, &error);
		lf_hook_bus_set_default_owner(hooks, NULL);

		if (!ok) {
			lf_hook_bus_disconnect_owner(hooks, owner);
			g_warning("feature %s not activated: %s", fc->id,
			          error != NULL ? error->message : "unknown error");
			continue;
		}

		((LfFeaturePrivate *)lf_feature_get_instance_private(feature))->active = TRUE;
		g_debug("feature %s active", fc->id);
		g_ptr_array_add(active, g_steal_pointer(&feature));
	}
	return active;
}

void
lf_feature_deactivate_all(
	LfGame    *game,
	GPtrArray *features
){
	guint i;

	g_return_if_fail(LF_IS_GAME(game));
	g_return_if_fail(features != NULL);

	for (i = features->len; i > 0; i--) {
		LfFeature *feature;
		LfFeatureClass *fc;
		g_autofree gchar *owner = NULL;

		feature = (LfFeature *)g_ptr_array_index(features, i - 1);
		fc = LF_FEATURE_GET_CLASS(feature);
		if (fc->deactivate != NULL)
			fc->deactivate(feature, game);

		owner = owner_for(fc->id);
		lf_hook_bus_disconnect_owner(lf_game_get_hooks(game), owner);
		((LfFeaturePrivate *)lf_feature_get_instance_private(feature))->active = FALSE;
	}
}
