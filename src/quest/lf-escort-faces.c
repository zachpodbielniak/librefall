/*
 * lf-escort-faces.c - the faces of the people a quest has follow the player
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Ported from Daggerfall Unity's
 * Game/UserInterface/HUDEscortingNPCFaces.cs (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): AddFace / DropFace
 * per Person, every face of a quest dropped when it ends, cleared by a
 * new game, kept in saves; RefreshFaces' portraits (an individual
 * faction's FACES.CIF face 0 .. 60, else the race's paper doll head of
 * the person's face; DFU only knows Breton and Redguard heads for
 * these, so do we).
 *
 * The faces are attached to the session as object data and fed by the
 * session's hooks; they consume the "face:*" quest requests at a late
 * priority so recorders and scripts still see them first.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"

#include <string.h>

#define FACES_DATA_KEY "lf-escort-faces"
#define FACES_HOOK_OWNER "escort-faces"
#define FACES_STATE_VERSION (1)
/* after every other quest-request handler */
#define FACES_PRIORITY (1000)

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

typedef struct {
	guint64  uid;
	guint    resource;
	gchar   *source;
} Face;

struct _LfEscortFaces {
	GObject     parent_instance;

	LfSession  *session;     /* weak pointer */
	LfHookBus  *hooks;       /* owned */
	GArray     *hook_ids;    /* guint */
	GArray     *faces;       /* Face */
	gboolean    restored;
};

G_DEFINE_FINAL_TYPE(LfEscortFaces, lf_escort_faces, G_TYPE_OBJECT)

static void
face_clear(gpointer data)
{
	g_free(((Face *)data)->source);
}

static void
lf_escort_faces_dispose(GObject *object)
{
	LfEscortFaces *self;
	guint i;

	self = LF_ESCORT_FACES(object);
	if (self->hooks != NULL) {
		for (i = 0; i < self->hook_ids->len; i++)
			lf_hook_bus_disconnect(self->hooks, g_array_index(self->hook_ids, guint, i));
		g_array_set_size(self->hook_ids, 0);
	}
	g_clear_object(&self->hooks);
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	self->session = NULL;
	G_OBJECT_CLASS(lf_escort_faces_parent_class)->dispose(object);
}

static void
lf_escort_faces_finalize(GObject *object)
{
	LfEscortFaces *self;

	self = LF_ESCORT_FACES(object);
	g_array_unref(self->faces);
	g_array_unref(self->hook_ids);
	G_OBJECT_CLASS(lf_escort_faces_parent_class)->finalize(object);
}

static void
lf_escort_faces_class_init(LfEscortFacesClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_escort_faces_dispose;
	object_class->finalize = lf_escort_faces_finalize;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
		NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_escort_faces_init(LfEscortFaces *self)
{
	self->faces = g_array_new(FALSE, FALSE, sizeof(Face));
	g_array_set_clear_func(self->faces, face_clear);
	self->hook_ids = g_array_new(FALSE, FALSE, sizeof(guint));
}

/* RefreshFaces: the portrait of a placed person */
static gchar *
portrait_of(
	LfEscortFaces *self,
	LfNpc         *npc
){
	g_autoptr(LfRaceTemplate) race = NULL;
	const LfFactionData *faction;
	const gchar *heads;
	LfRace npc_race;
	gboolean female;
	gint face;

	face = lf_npc_get_face(npc);
	faction = lf_session_get_factions(self->session) != NULL
	          ? lf_faction_table_get_faction(lf_session_get_factions(self->session),
	                                         lf_npc_get_faction_id(npc))
	          : NULL;
	if (faction != NULL && faction->type == LF_FACTION_TYPE_INDIVIDUAL && face >= 0 && face <= 60)
		return g_strdup_printf("cif:FACES.CIF/%d/0", face);

	/* the generic faces: Breton or Redguard heads */
	npc_race = lf_npc_get_race(npc) == LF_RACE_REDGUARD ? LF_RACE_REDGUARD : LF_RACE_BRETON;
	female = lf_npc_get_gender(npc) == LF_MOBILE_GENDER_FEMALE;
	if (lf_session_get_tables(self->session) != NULL)
		race = lf_race_template_lookup(lf_session_get_tables(self->session), npc_race, NULL);
	heads = race != NULL ? (female ? race->heads_female : race->heads_male) : NULL;
	if (heads == NULL)
		heads = female ? "FACE10I0.CIF" : "FACE00I0.CIF";
	return g_strdup_printf("cif:%s/%d/0", heads, MAX(face, 0) % 10);
}

/* --- hooks --- */

static gboolean
on_quest_request(
	LfHookEvent *event,
	gpointer     user_data
){
	LfEscortFaces *self;
	const gchar *request;
	gint64 uid;
	gint64 resource;

	self = LF_ESCORT_FACES(user_data);
	request = lf_hook_event_get_string(event, "request");
	if (request == NULL || self->session == NULL)
		return FALSE;
	uid = lf_hook_event_get_int(event, "uid", 0);
	resource = lf_hook_event_get_int(event, "value", -1);
	if (resource < 0)
		return FALSE;
	if (strcmp(request, "face:add") == 0) {
		g_autofree gchar *source = NULL;
		LfQuestSessionWorld *world;
		LfNpc *npc;

		world = lf_session_get_quest_world(self->session);
		npc = world != NULL ? lf_quest_session_world_get_person(world, (guint64)uid,
		                                                        (guint)resource) : NULL;
		source = npc != NULL ? portrait_of(self, npc) : g_strdup("cif:FACE00I0.CIF/0/0");
		lf_escort_faces_add(self, (guint64)uid, (guint)resource, source);
		return TRUE;
	}
	if (strcmp(request, "face:drop") == 0) {
		lf_escort_faces_drop(self, (guint64)uid, (gint)resource);
		return TRUE;
	}
	return FALSE;
}

static gboolean
on_quest_ended(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_escort_faces_drop(LF_ESCORT_FACES(user_data), (guint64)lf_hook_event_get_int(event, "uid", 0),
	                     -1);
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_escort_faces_clear(LF_ESCORT_FACES(user_data));
	return FALSE;
}

static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfEscortFaces *self;

	(void)event;
	self = LF_ESCORT_FACES(user_data);
	if (!self->restored)
		lf_escort_faces_clear(self);
	self->restored = FALSE;
	return FALSE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_escort_faces_save_state(LF_ESCORT_FACES(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	LfEscortFaces *self;

	self = LF_ESCORT_FACES(user_data);
	if (!lf_escort_faces_restore_state(self, state, error))
		return FALSE;
	self->restored = TRUE;
	return TRUE;
}

static void
connect_hook(
	LfEscortFaces *self,
	LfHookPoint    point,
	LfHookFunc     func,
	gint           priority
){
	guint id;

	id = lf_hook_bus_connect_full(self->hooks, point, FACES_HOOK_OWNER, func, self, NULL, priority);
	g_array_append_val(self->hook_ids, id);
}

LfEscortFaces *
lf_escort_faces_attach(LfSession *session)
{
	LfEscortFaces *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_escort_faces_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfEscortFaces *)g_object_new(LF_TYPE_ESCORT_FACES, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), FACES_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		connect_hook(self, LF_HOOK_QUEST_REQUEST, on_quest_request, FACES_PRIORITY);
		connect_hook(self, LF_HOOK_QUEST_ENDED, on_quest_ended, 0);
		connect_hook(self, LF_HOOK_NEW_GAME, on_new_game, -50);
		connect_hook(self, LF_HOOK_LOAD, on_load, -50);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_ESCORT_FACES_SAVE_SECTION, LF_SAVE_VERSION_ESCORT_FACES,
		                              section_save, section_load,
		                              g_object_ref(self), g_object_unref);
	return self;
}

LfEscortFaces *
lf_escort_faces_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfEscortFaces *)g_object_get_data(G_OBJECT(session), FACES_DATA_KEY);
}

void
lf_escort_faces_add(
	LfEscortFaces *self,
	guint64        uid,
	guint          resource,
	const gchar   *source
){
	Face face;
	guint i;

	g_return_if_fail(LF_IS_ESCORT_FACES(self));
	g_return_if_fail(source != NULL);

	for (i = 0; i < self->faces->len; i++) {
		Face *known;

		known = &g_array_index(self->faces, Face, i);
		if (known->uid == uid && known->resource == resource) {
			g_free(known->source);
			known->source = g_strdup(source);
			g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
			return;
		}
	}
	face.uid = uid;
	face.resource = resource;
	face.source = g_strdup(source);
	g_array_append_val(self->faces, face);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

gboolean
lf_escort_faces_drop(
	LfEscortFaces *self,
	guint64        uid,
	gint           resource
){
	gboolean dropped;
	guint i;

	g_return_val_if_fail(LF_IS_ESCORT_FACES(self), FALSE);

	dropped = FALSE;
	i = 0;
	while (i < self->faces->len) {
		Face *face;

		face = &g_array_index(self->faces, Face, i);
		if (face->uid == uid && (resource < 0 || face->resource == (guint)resource)) {
			g_array_remove_index(self->faces, i);
			dropped = TRUE;
		} else {
			i++;
		}
	}
	if (dropped)
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return dropped;
}

guint
lf_escort_faces_get_count(LfEscortFaces *self)
{
	g_return_val_if_fail(LF_IS_ESCORT_FACES(self), 0);

	return self->faces->len;
}

const gchar *
lf_escort_faces_get_source(
	LfEscortFaces *self,
	guint          index
){
	g_return_val_if_fail(LF_IS_ESCORT_FACES(self), NULL);

	if (index >= self->faces->len)
		return NULL;
	return g_array_index(self->faces, Face, index).source;
}

void
lf_escort_faces_clear(LfEscortFaces *self)
{
	g_return_if_fail(LF_IS_ESCORT_FACES(self));

	if (self->faces->len == 0)
		return;
	g_array_set_size(self->faces, 0);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

GVariant *
lf_escort_faces_save_state(LfEscortFaces *self)
{
	GVariantBuilder builder;
	GVariantBuilder faces;
	guint i;

	g_return_val_if_fail(LF_IS_ESCORT_FACES(self), NULL);

	g_variant_builder_init(&faces, G_VARIANT_TYPE("a(tus)"));
	for (i = 0; i < self->faces->len; i++) {
		const Face *face;

		face = &g_array_index(self->faces, Face, i);
		g_variant_builder_add(&faces, "(tus)", face->uid, face->resource, face->source);
	}
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(FACES_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "faces", g_variant_builder_end(&faces));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

gboolean
lf_escort_faces_restore_state(
	LfEscortFaces  *self,
	GVariant       *state,
	GError        **error
){
	g_autoptr(GVariant) faces = NULL;
	GVariantIter iter;
	guint32 version;
	guint64 uid;
	guint32 resource;
	const gchar *source;

	g_return_val_if_fail(LF_IS_ESCORT_FACES(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(state, "version", "u", &version) || version != FACES_STATE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "escort faces: malformed state");
		return FALSE;
	}
	faces = g_variant_lookup_value(state, "faces", G_VARIANT_TYPE("a(tus)"));
	if (faces == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "escort faces: no faces");
		return FALSE;
	}
	g_array_set_size(self->faces, 0);
	g_variant_iter_init(&iter, faces);
	while (g_variant_iter_next(&iter, "(tu&s)", &uid, &resource, &source)) {
		Face face;

		face.uid = uid;
		face.resource = resource;
		face.source = g_strdup(source);
		g_array_append_val(self->faces, face);
	}
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return TRUE;
}
