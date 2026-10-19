/*
 * lf-hook-event.c - payload passed to hook handlers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"
#include "hooks/lf-hook-event-private.h"

struct _LfHookEvent {
	GObject         parent_instance;

	LfHookPoint     point;
	GHashTable     *fields;        /* gchar* -> GValue* (owned) */
	GObject        *subject;       /* transform target (owned, nullable) */
	LfHookDecision  current_vote;  /* vote of the handler being run */
	LfHookDecision  decision;      /* combined outcome after emission */
};

G_DEFINE_FINAL_TYPE(LfHookEvent, lf_hook_event, G_TYPE_OBJECT)

/* --- field storage helpers --- */

static void
free_gvalue(gpointer data)
{
	GValue *value;

	value = (GValue *)data;
	g_value_unset(value);
	g_free(value);
}

/*
 * store_value:
 * Takes ownership of @value (a heap GValue) and stores it under @key,
 * replacing any previous field of that name.
 */
static void
store_value(
	LfHookEvent *self,
	const gchar *key,
	GValue      *value
){
	g_hash_table_replace(self->fields, g_strdup(key), value);
}

static GValue *
new_value(GType type)
{
	GValue *value;

	value = g_new0(GValue, 1);
	g_value_init(value, type);
	return value;
}

/* --- GObject lifecycle --- */

static void
lf_hook_event_dispose(GObject *object)
{
	LfHookEvent *self;

	self = LF_HOOK_EVENT(object);

	/* object fields hold references; drop them in dispose so cycles
	 * through handler data are broken early */
	g_hash_table_remove_all(self->fields);
	g_clear_object(&self->subject);

	G_OBJECT_CLASS(lf_hook_event_parent_class)->dispose(object);
}

static void
lf_hook_event_finalize(GObject *object)
{
	LfHookEvent *self;

	self = LF_HOOK_EVENT(object);
	g_hash_table_unref(self->fields);

	G_OBJECT_CLASS(lf_hook_event_parent_class)->finalize(object);
}

static void
lf_hook_event_class_init(LfHookEventClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_hook_event_dispose;
	object_class->finalize = lf_hook_event_finalize;
}

static void
lf_hook_event_init(LfHookEvent *self)
{
	self->fields = g_hash_table_new_full(g_str_hash, g_str_equal,
	                                     g_free, free_gvalue);
	self->subject = NULL;
	self->current_vote = LF_HOOK_DECISION_NO_OPINION;
	self->decision = LF_HOOK_DECISION_NO_OPINION;
}

/* --- public API --- */

LfHookEvent *
lf_hook_event_new(LfHookPoint point)
{
	LfHookEvent *self;

	g_return_val_if_fail(point < LF_HOOK_LAST, NULL);

	self = (LfHookEvent *)g_object_new(LF_TYPE_HOOK_EVENT, NULL);
	self->point = point;
	return self;
}

LfHookPoint
lf_hook_event_get_point(LfHookEvent *self)
{
	g_return_val_if_fail(LF_IS_HOOK_EVENT(self), LF_HOOK_LAST);
	return self->point;
}

void
lf_hook_event_set_string(
	LfHookEvent *self,
	const gchar *key,
	const gchar *value
){
	GValue *gv;

	g_return_if_fail(LF_IS_HOOK_EVENT(self));
	g_return_if_fail(key != NULL);

	if (value == NULL) {
		g_hash_table_remove(self->fields, key);
		return;
	}

	gv = new_value(G_TYPE_STRING);
	g_value_set_string(gv, value);
	store_value(self, key, gv);
}

const gchar *
lf_hook_event_get_string(
	LfHookEvent *self,
	const gchar *key
){
	GValue *gv;

	g_return_val_if_fail(LF_IS_HOOK_EVENT(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	gv = (GValue *)g_hash_table_lookup(self->fields, key);
	if (gv == NULL || !G_VALUE_HOLDS_STRING(gv))
		return NULL;
	return g_value_get_string(gv);
}

void
lf_hook_event_set_int(
	LfHookEvent *self,
	const gchar *key,
	gint64       value
){
	GValue *gv;

	g_return_if_fail(LF_IS_HOOK_EVENT(self));
	g_return_if_fail(key != NULL);

	gv = new_value(G_TYPE_INT64);
	g_value_set_int64(gv, value);
	store_value(self, key, gv);
}

gint64
lf_hook_event_get_int(
	LfHookEvent *self,
	const gchar *key,
	gint64       default_value
){
	GValue *gv;

	g_return_val_if_fail(LF_IS_HOOK_EVENT(self), default_value);
	g_return_val_if_fail(key != NULL, default_value);

	gv = (GValue *)g_hash_table_lookup(self->fields, key);
	if (gv == NULL || !G_VALUE_HOLDS_INT64(gv))
		return default_value;
	return g_value_get_int64(gv);
}

void
lf_hook_event_set_double(
	LfHookEvent *self,
	const gchar *key,
	gdouble      value
){
	GValue *gv;

	g_return_if_fail(LF_IS_HOOK_EVENT(self));
	g_return_if_fail(key != NULL);

	gv = new_value(G_TYPE_DOUBLE);
	g_value_set_double(gv, value);
	store_value(self, key, gv);
}

gdouble
lf_hook_event_get_double(
	LfHookEvent *self,
	const gchar *key,
	gdouble      default_value
){
	GValue *gv;

	g_return_val_if_fail(LF_IS_HOOK_EVENT(self), default_value);
	g_return_val_if_fail(key != NULL, default_value);

	gv = (GValue *)g_hash_table_lookup(self->fields, key);
	if (gv == NULL)
		return default_value;
	if (G_VALUE_HOLDS_DOUBLE(gv))
		return g_value_get_double(gv);
	if (G_VALUE_HOLDS_INT64(gv))
		return (gdouble)g_value_get_int64(gv);
	return default_value;
}

void
lf_hook_event_set_boolean(
	LfHookEvent *self,
	const gchar *key,
	gboolean     value
){
	GValue *gv;

	g_return_if_fail(LF_IS_HOOK_EVENT(self));
	g_return_if_fail(key != NULL);

	gv = new_value(G_TYPE_BOOLEAN);
	g_value_set_boolean(gv, value);
	store_value(self, key, gv);
}

gboolean
lf_hook_event_get_boolean(
	LfHookEvent *self,
	const gchar *key,
	gboolean     default_value
){
	GValue *gv;

	g_return_val_if_fail(LF_IS_HOOK_EVENT(self), default_value);
	g_return_val_if_fail(key != NULL, default_value);

	gv = (GValue *)g_hash_table_lookup(self->fields, key);
	if (gv == NULL || !G_VALUE_HOLDS_BOOLEAN(gv))
		return default_value;
	return g_value_get_boolean(gv);
}

void
lf_hook_event_set_object(
	LfHookEvent *self,
	const gchar *key,
	gpointer     object
){
	GValue *gv;

	g_return_if_fail(LF_IS_HOOK_EVENT(self));
	g_return_if_fail(key != NULL);
	g_return_if_fail(object == NULL || G_IS_OBJECT(object));

	if (object == NULL) {
		g_hash_table_remove(self->fields, key);
		return;
	}

	gv = new_value(G_TYPE_OBJECT);
	g_value_set_object(gv, object);
	store_value(self, key, gv);
}

gpointer
lf_hook_event_get_object(
	LfHookEvent *self,
	const gchar *key
){
	GValue *gv;

	g_return_val_if_fail(LF_IS_HOOK_EVENT(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	gv = (GValue *)g_hash_table_lookup(self->fields, key);
	if (gv == NULL || !G_VALUE_HOLDS_OBJECT(gv))
		return NULL;
	return g_value_get_object(gv);
}

gboolean
lf_hook_event_has_field(
	LfHookEvent *self,
	const gchar *key
){
	g_return_val_if_fail(LF_IS_HOOK_EVENT(self), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	return g_hash_table_contains(self->fields, key);
}

gchar **
lf_hook_event_list_fields(LfHookEvent *self)
{
	GHashTableIter iter;
	gpointer key;
	GPtrArray *names;

	g_return_val_if_fail(LF_IS_HOOK_EVENT(self), NULL);

	names = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->fields);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(names, g_strdup((const gchar *)key));

	/* sorted so scripts and tests see a stable order */
	g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);
	g_ptr_array_add(names, NULL);
	return (gchar **)g_ptr_array_free(names, FALSE);
}

void
lf_hook_event_set_subject(
	LfHookEvent *self,
	gpointer     subject
){
	g_return_if_fail(LF_IS_HOOK_EVENT(self));
	g_return_if_fail(subject == NULL || G_IS_OBJECT(subject));

	g_set_object(&self->subject, (GObject *)subject);
}

gpointer
lf_hook_event_get_subject(LfHookEvent *self)
{
	g_return_val_if_fail(LF_IS_HOOK_EVENT(self), NULL);
	return self->subject;
}

void
lf_hook_event_vote(
	LfHookEvent    *self,
	LfHookDecision  decision
){
	g_return_if_fail(LF_IS_HOOK_EVENT(self));
	self->current_vote = decision;
}

LfHookDecision
lf_hook_event_get_decision(LfHookEvent *self)
{
	g_return_val_if_fail(LF_IS_HOOK_EVENT(self), LF_HOOK_DECISION_NO_OPINION);
	return self->decision;
}

GVariant *
lf_hook_event_to_variant(LfHookEvent *self)
{
	GVariantBuilder builder;
	GHashTableIter iter;
	gpointer key;
	gpointer data;

	g_return_val_if_fail(LF_IS_HOOK_EVENT(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "hook",
	                      g_variant_new_string(
	                          lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)self->point)));

	g_hash_table_iter_init(&iter, self->fields);
	while (g_hash_table_iter_next(&iter, &key, &data)) {
		GValue *gv;
		GVariant *v;

		gv = (GValue *)data;
		v = NULL;

		if (G_VALUE_HOLDS_STRING(gv))
			v = g_variant_new_string(g_value_get_string(gv));
		else if (G_VALUE_HOLDS_INT64(gv))
			v = g_variant_new_int64(g_value_get_int64(gv));
		else if (G_VALUE_HOLDS_DOUBLE(gv))
			v = g_variant_new_double(g_value_get_double(gv));
		else if (G_VALUE_HOLDS_BOOLEAN(gv))
			v = g_variant_new_boolean(g_value_get_boolean(gv));

		/* objects cannot cross a GVariant boundary; skip them */
		if (v != NULL)
			g_variant_builder_add(&builder, "{sv}", (const gchar *)key, v);
	}

	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- private API used by LfHookBus --- */

void
lf_hook_event_begin_handler(LfHookEvent *self)
{
	self->current_vote = LF_HOOK_DECISION_NO_OPINION;
}

LfHookDecision
lf_hook_event_end_handler(LfHookEvent *self)
{
	return self->current_vote;
}

void
lf_hook_event_set_decision(
	LfHookEvent    *self,
	LfHookDecision  decision
){
	self->decision = decision;
}

/* --- private --- */

const GValue *
lf_hook_event_peek_field(
	LfHookEvent *self,
	const gchar *key
){
	g_return_val_if_fail(LF_IS_HOOK_EVENT(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	return (const GValue *)g_hash_table_lookup(self->fields, key);
}

/* g_ptr_array_sort() hands pointers to the elements */
static gint
compare_keys(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

gchar **
lf_hook_event_list_object_keys(LfHookEvent *self)
{
	g_autoptr(GPtrArray) keys = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer data;

	g_return_val_if_fail(LF_IS_HOOK_EVENT(self), NULL);

	keys = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->fields);
	while (g_hash_table_iter_next(&iter, &key, &data)) {
		if (G_VALUE_HOLDS_OBJECT((GValue *)data) && g_value_get_object((GValue *)data) != NULL)
			g_ptr_array_add(keys, g_strdup((const gchar *)key));
	}
	g_ptr_array_sort(keys, compare_keys);
	g_ptr_array_add(keys, NULL);
	return (gchar **)g_ptr_array_free(g_steal_pointer(&keys), FALSE);
}
