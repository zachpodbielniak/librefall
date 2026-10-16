/*
 * lf-npc-manager.c - the people of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton.  Real: the object, the session it
 * follows, the list of people (add, remove, find, count), the click
 * dispatch (the %LF_HOOK_NPC_CLICKED hook, then the info message or
 * LfNpcManager::npc-activated) and an empty save state.  Stubs ("M6
 * contract stub: U6.3 implements it"): placing static NPCs, townsfolk,
 * picking, guards, drawing.  U6.3 ports Daggerfall Unity's StaticNPC
 * placement, PopulationManager and PlayerActivate's person dispatch
 * here (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"

struct _LfNpcManager {
	GObject     parent_instance;

	LfConfig   *config;    /* owned */
	LfHookBus  *hooks;     /* owned */
	LfRandom   *random;    /* owned */
	LfSession  *session;   /* weak */
	GPtrArray  *npcs;      /* owned LfNpc */
};

G_DEFINE_FINAL_TYPE(LfNpcManager, lf_npc_manager, G_TYPE_OBJECT)

enum {
	SIGNAL_NPC_ACTIVATED,
	SIGNAL_NPC_ADDED,
	SIGNAL_NPC_REMOVED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_npc_manager_dispose(GObject *object)
{
	LfNpcManager *self;

	self = LF_NPC_MANAGER(object);
	g_clear_weak_pointer(&self->session);
	g_clear_pointer(&self->npcs, g_ptr_array_unref);
	g_clear_object(&self->random);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_npc_manager_parent_class)->dispose(object);
}

static void
lf_npc_manager_class_init(LfNpcManagerClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_npc_manager_dispose;

	/* documented in lf-npc-manager.h */
	signals[SIGNAL_NPC_ACTIVATED] = g_signal_new("npc-activated",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 2, LF_TYPE_NPC, LF_TYPE_NPC_SERVICE);
	signals[SIGNAL_NPC_ADDED] = g_signal_new("npc-added",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, LF_TYPE_NPC);
	signals[SIGNAL_NPC_REMOVED] = g_signal_new("npc-removed",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, LF_TYPE_NPC);
}

static void
lf_npc_manager_init(LfNpcManager *self)
{
	self->npcs = g_ptr_array_new_with_free_func(g_object_unref);
}

LfNpcManager *
lf_npc_manager_new(
	LfConfig  *config,
	LfHookBus *hooks,
	LfRandom  *random
){
	LfNpcManager *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	self = (LfNpcManager *)g_object_new(LF_TYPE_NPC_MANAGER, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->random = (LfRandom *)g_object_ref(random);
	return self;
}

/*
 * lf_npc_manager_attach:
 * Real part: the weak session.  M6 contract stub: U6.3 connects to the
 * world's space changes and places the people.
 */
void
lf_npc_manager_attach(
	LfNpcManager *self,
	LfSession    *session
){
	g_return_if_fail(LF_IS_NPC_MANAGER(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	g_set_weak_pointer(&self->session, session);
}

guint
lf_npc_manager_get_count(LfNpcManager *self)
{
	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), 0);

	return self->npcs->len;
}

LfNpc *
lf_npc_manager_get_npc(
	LfNpcManager *self,
	guint         index
){
	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), NULL);

	return index < self->npcs->len ? (LfNpc *)g_ptr_array_index(self->npcs, index) : NULL;
}

LfNpc *
lf_npc_manager_find(
	LfNpcManager *self,
	guint64       load_id
){
	guint i;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), NULL);

	for (i = 0; i < self->npcs->len; i++) {
		LfNpc *npc;

		npc = (LfNpc *)g_ptr_array_index(self->npcs, i);
		if (lf_npc_get_load_id(npc) == load_id)
			return npc;
	}
	return NULL;
}

LfNpc *
lf_npc_manager_find_in_building(
	LfNpcManager *self,
	gint          key,
	gint          faction_id
){
	guint i;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), NULL);

	for (i = 0; i < self->npcs->len; i++) {
		LfNpc *npc;

		npc = (LfNpc *)g_ptr_array_index(self->npcs, i);
		if (lf_npc_get_building_key(npc) != key || lf_npc_is_dead(npc))
			continue;
		if (faction_id == 0 || lf_npc_get_faction_id(npc) == faction_id)
			return npc;
	}
	return NULL;
}

void
lf_npc_manager_add(
	LfNpcManager *self,
	LfNpc        *npc
){
	g_return_if_fail(LF_IS_NPC_MANAGER(self));
	g_return_if_fail(LF_IS_NPC(npc));

	if (g_ptr_array_find(self->npcs, npc, NULL))
		return;
	g_ptr_array_add(self->npcs, g_object_ref(npc));
	g_signal_emit(self, signals[SIGNAL_NPC_ADDED], 0, npc);
}

gboolean
lf_npc_manager_remove(
	LfNpcManager *self,
	LfNpc        *npc
){
	g_autoptr(LfNpc) keep = NULL;
	guint index;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), FALSE);
	g_return_val_if_fail(LF_IS_NPC(npc), FALSE);

	if (!g_ptr_array_find(self->npcs, npc, &index))
		return FALSE;
	keep = (LfNpc *)g_object_ref(npc);
	g_ptr_array_remove_index(self->npcs, index);
	g_signal_emit(self, signals[SIGNAL_NPC_REMOVED], 0, npc);
	return TRUE;
}

/*
 * lf_npc_manager_click:
 * The hook first; an unconsumed click does the mode's default.  Steal
 * (pickpocketing) is the crime system's (U6.6,
 * lf_crime_system_pickpocket()): townsfolk and guards are pickpocketed,
 * a static person answers a steal click as any other click (DFU
 * PlayerActivate.ActivateStaticNPC).
 */
gboolean
lf_npc_manager_click(
	LfNpcManager      *self,
	LfSession         *session,
	LfNpc             *npc,
	LfActivationMode   mode,
	GError           **error
){
	g_autoptr(LfHookEvent) event = NULL;
	const gchar *nick;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(LF_IS_NPC(npc), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (lf_npc_is_dead(npc))
		return FALSE;

	/* --- the consumable hook: quest persons, mods --- */
	event = lf_hook_event_new(LF_HOOK_NPC_CLICKED);
	lf_hook_event_set_int(event, "load-id", (gint64)lf_npc_get_load_id(npc));
	if (lf_npc_get_name(npc) != NULL)
		lf_hook_event_set_string(event, "name", lf_npc_get_name(npc));
	lf_hook_event_set_int(event, "faction", lf_npc_get_faction_id(npc));
	nick = lf_enum_to_nick(LF_TYPE_NPC_KIND, (gint)lf_npc_get_kind(npc));
	if (nick != NULL)
		lf_hook_event_set_string(event, "kind", nick);
	nick = lf_enum_to_nick(LF_TYPE_NPC_SERVICE, (gint)lf_npc_get_service(npc));
	if (nick != NULL)
		lf_hook_event_set_string(event, "service", nick);
	lf_hook_event_set_int(event, "building-key", lf_npc_get_building_key(npc));
	nick = lf_enum_to_nick(LF_TYPE_ACTIVATION_MODE, (gint)mode);
	if (nick != NULL)
		lf_hook_event_set_string(event, "mode", nick);
	lf_hook_event_set_subject(event, G_OBJECT(npc));
	if (lf_hook_bus_emit(self->hooks, event))
		return TRUE;

	/* --- the mode's default --- */
	switch (mode) {
	case LF_ACTIVATION_MODE_INFO:
		if (lf_npc_get_name(npc) != NULL) {
			g_autofree gchar *text = NULL;

			text = g_strdup_printf("You see %s.", lf_npc_get_name(npc));
			lf_session_post_message(session, text);
		}
		return TRUE;
	case LF_ACTIVATION_MODE_STEAL:
		/* U6.6 (m6-crime): pickpocketing */
		if (lf_npc_get_kind(npc) != LF_NPC_KIND_STATIC && lf_session_get_crime(session) != NULL)
			return lf_crime_system_pickpocket(lf_session_get_crime(session), session, npc, error);
		g_signal_emit(self, signals[SIGNAL_NPC_ACTIVATED], 0, npc, lf_npc_get_service(npc));
		return TRUE;
	default:
		g_signal_emit(self, signals[SIGNAL_NPC_ACTIVATED], 0, npc, lf_npc_get_service(npc));
		return TRUE;
	}
}

/* M6 contract stub: U6.3 implements it (an empty, valid state) */
GVariant *
lf_npc_manager_save_state(LfNpcManager *self)
{
	GVariantBuilder builder;

	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_uint32(LF_NPC_MANAGER_STATE_VERSION));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* M6 contract stub: U6.3 implements it (accepts any vardict) */
gboolean
lf_npc_manager_restore_state(
	LfNpcManager  *self,
	GVariant      *state,
	GError       **error
){
	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "npcs: state is not a{sv}");
		return FALSE;
	}
	return TRUE;
}

/* M6 contract stub: U6.3 implements it */
void
lf_npc_manager_update(
	LfNpcManager *self,
	LfSession    *session,
	gdouble       delta
){
	g_return_if_fail(LF_IS_NPC_MANAGER(self));

	(void)session;
	(void)delta;
}

/* M6 contract stub: U6.3 implements it */
void
lf_npc_manager_translate(
	LfNpcManager *self,
	const gfloat *offset
){
	g_return_if_fail(LF_IS_NPC_MANAGER(self));

	(void)offset;
}

/* M6 contract stub: U6.3 implements it */
LfNpc *
lf_npc_manager_pick(
	LfNpcManager *self,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        reach,
	gfloat       *distance
){
	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), NULL);

	(void)origin;
	(void)direction;
	(void)reach;
	(void)distance;
	return NULL;
}

/* M6 contract stub: U6.3 implements it */
LfCityNavigation *
lf_npc_manager_get_navigation(LfNpcManager *self)
{
	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), NULL);

	return NULL;
}

/* M6 contract stub: U6.3 implements it */
guint
lf_npc_manager_spawn_guards(
	LfNpcManager  *self,
	LfSession     *session,
	guint          count,
	GError       **error
){
	g_return_val_if_fail(LF_IS_NPC_MANAGER(self), 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	(void)session;
	(void)count;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_npc_manager_spawn_guards: not implemented yet (U6.3)");
	return 0;
}

/* M6 contract stub: U6.3 implements it */
void
lf_npc_manager_draw(
	LfNpcManager *self,
	LfAssets     *assets,
	const gfloat *eye
){
	g_return_if_fail(LF_IS_NPC_MANAGER(self));

	(void)assets;
	(void)eye;
}

/* M6 contract stub: U6.3 implements it */
void
lf_npc_manager_release_gpu(LfNpcManager *self)
{
	g_return_if_fail(LF_IS_NPC_MANAGER(self));
}
