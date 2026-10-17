/*
 * lf-quest.c - the quest IR: resources, tasks, actions and messages
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Storage: messages, resources, tasks and actions are GPtrArrays of
 * boxed records owned by the quest; two hash tables map bare names to
 * resource and task indices; every task keeps a GArray of its action
 * indices in run order.  Everything is checked when it is added, so
 * the machine can trust indices and argument kinds without re-checking.
 */

#include "librefall.h"
#include "quest/lf-quest.h"

#include <string.h>

struct _LfQuest {
	GObject             parent_instance;

	gchar              *name;
	gchar              *display_name;
	LfQuestSourceKind   source;
	gint                faction_id;

	GPtrArray          *messages;       /* LfQuestMessage */
	GHashTable         *message_ids;    /* id -> LfQuestMessage (borrowed) */
	GPtrArray          *resources;      /* LfQuestResource */
	GHashTable         *resource_names; /* bare name -> index + 1 */
	GPtrArray          *tasks;          /* LfQuestTask */
	GHashTable         *task_names;     /* bare name -> index + 1 */
	GPtrArray          *task_actions;   /* per task: GArray of guint */
	GPtrArray          *actions;        /* LfQuestAction */
	GPtrArray          *warnings;       /* gchar *, NULL-terminated */
};

G_DEFINE_FINAL_TYPE(LfQuest, lf_quest, G_TYPE_OBJECT)

/* --- LfQuestArg --- */

G_DEFINE_BOXED_TYPE(LfQuestArg, lf_quest_arg, lf_quest_arg_copy, lf_quest_arg_free)

LfQuestArg *
lf_quest_arg_copy(const LfQuestArg *arg)
{
	LfQuestArg *copy;

	g_return_val_if_fail(arg != NULL, NULL);

	copy = g_new0(LfQuestArg, 1);
	*copy = *arg;
	copy->text = g_strdup(arg->text);
	return copy;
}

void
lf_quest_arg_free(LfQuestArg *arg)
{
	if (arg == NULL)
		return;
	g_free(arg->text);
	g_free(arg);
}

void
lf_quest_arg_none(LfQuestArg *arg)
{
	g_return_if_fail(arg != NULL);

	memset(arg, 0, sizeof(LfQuestArg));
	arg->kind = LF_QUEST_ARG_NONE;
	arg->index = -1;
}

void
lf_quest_arg_task(
	LfQuestArg *arg,
	guint       task,
	guint       flags
){
	lf_quest_arg_none(arg);
	arg->kind = LF_QUEST_ARG_TASK;
	arg->index = (gint)task;
	arg->flags = flags;
}

void
lf_quest_arg_resource(
	LfQuestArg     *arg,
	LfQuestArgKind  kind,
	guint           resource
){
	lf_quest_arg_none(arg);
	arg->kind = kind;
	arg->index = (gint)resource;
}

void
lf_quest_arg_int(
	LfQuestArg *arg,
	gint64      value
){
	lf_quest_arg_none(arg);
	arg->kind = LF_QUEST_ARG_INT;
	arg->value = value;
}

/*
 * The string is borrowed here and copied by lf_quest_add_action(); a
 * caller-built argument array therefore owns nothing.
 */
void
lf_quest_arg_string(
	LfQuestArg  *arg,
	const gchar *text
){
	lf_quest_arg_none(arg);
	if (text == NULL)
		return;
	arg->kind = LF_QUEST_ARG_STRING;
	arg->text = (gchar *)text;
}

LfQuestArgKind
lf_quest_arg_kind_for_resource(LfQuestResourceKind kind)
{
	switch (kind) {
	case LF_QUEST_RESOURCE_PLACE:  return LF_QUEST_ARG_PLACE;
	case LF_QUEST_RESOURCE_PERSON: return LF_QUEST_ARG_PERSON;
	case LF_QUEST_RESOURCE_ITEM:   return LF_QUEST_ARG_ITEM;
	case LF_QUEST_RESOURCE_FOE:    return LF_QUEST_ARG_FOE;
	case LF_QUEST_RESOURCE_CLOCK:  return LF_QUEST_ARG_CLOCK;
	default:                       return LF_QUEST_ARG_NONE;
	}
}

/* --- LfQuestAction --- */

G_DEFINE_BOXED_TYPE(LfQuestAction, lf_quest_action, lf_quest_action_copy, lf_quest_action_free)

LfQuestAction *
lf_quest_action_copy(const LfQuestAction *action)
{
	LfQuestAction *copy;
	guint i;

	g_return_val_if_fail(action != NULL, NULL);

	copy = g_new0(LfQuestAction, 1);
	*copy = *action;
	copy->source = g_strdup(action->source);
	copy->args = g_new0(LfQuestArg, action->n_args > 0 ? action->n_args : 1);
	for (i = 0; i < action->n_args; i++) {
		copy->args[i] = action->args[i];
		copy->args[i].text = g_strdup(action->args[i].text);
	}
	return copy;
}

void
lf_quest_action_free(LfQuestAction *action)
{
	guint i;

	if (action == NULL)
		return;
	for (i = 0; i < action->n_args; i++)
		g_free(action->args[i].text);
	g_free(action->args);
	g_free(action->source);
	g_free(action);
}

/* --- LfQuestResource --- */

G_DEFINE_BOXED_TYPE(LfQuestResource, lf_quest_resource,
	lf_quest_resource_copy, lf_quest_resource_free)

void
lf_quest_resource_init(
	LfQuestResource     *resource,
	LfQuestResourceKind  kind,
	const gchar         *name
){
	g_return_if_fail(resource != NULL);

	memset(resource, 0, sizeof(LfQuestResource));
	resource->kind = kind;
	resource->name = (gchar *)name;
	resource->place_scope = LF_QUEST_PLACE_REMOTE;
	resource->place_p1 = -1;
	resource->place_p2 = -1;
	resource->place_p3 = -1;
	resource->person_group = -1;
	resource->person_faction = -1;
	resource->person_gender = LF_QUEST_GENDER_ANY;
	resource->person_face = -1;
	resource->person_locality = LF_QUEST_LOCALITY_ANY;
	resource->item_kind = LF_QUEST_ITEM_ITEM;
	resource->item_group = -1;
	resource->item_subgroup = -1;
	resource->item_template = -1;
	resource->item_key = -1;
	resource->gold_min = -1;
	resource->gold_max = -1;
	resource->foe_type = -1;
	resource->foe_count = 1;
	resource->qbn_record = -1;
}

LfQuestResource *
lf_quest_resource_copy(const LfQuestResource *resource)
{
	LfQuestResource *copy;

	g_return_val_if_fail(resource != NULL, NULL);

	copy = g_new0(LfQuestResource, 1);
	*copy = *resource;
	copy->name = g_strdup(resource->name);
	copy->place_site = g_strdup(resource->place_site);
	copy->person_individual = g_strdup(resource->person_individual);
	copy->item_name = g_strdup(resource->item_name);
	return copy;
}

void
lf_quest_resource_free(LfQuestResource *resource)
{
	if (resource == NULL)
		return;
	g_free(resource->name);
	g_free(resource->place_site);
	g_free(resource->person_individual);
	g_free(resource->item_name);
	g_free(resource);
}

/* --- LfQuestTask --- */

G_DEFINE_BOXED_TYPE(LfQuestTask, lf_quest_task, lf_quest_task_copy, lf_quest_task_free)

LfQuestTask *
lf_quest_task_copy(const LfQuestTask *task)
{
	LfQuestTask *copy;

	g_return_val_if_fail(task != NULL, NULL);

	copy = g_new0(LfQuestTask, 1);
	*copy = *task;
	copy->name = g_strdup(task->name);
	return copy;
}

void
lf_quest_task_free(LfQuestTask *task)
{
	if (task == NULL)
		return;
	g_free(task->name);
	g_free(task);
}

/* --- LfQuestMessage --- */

G_DEFINE_BOXED_TYPE(LfQuestMessage, lf_quest_message,
	lf_quest_message_copy, lf_quest_message_free)

LfQuestMessage *
lf_quest_message_copy(const LfQuestMessage *message)
{
	LfQuestMessage *copy;

	g_return_val_if_fail(message != NULL, NULL);

	copy = g_new0(LfQuestMessage, 1);
	copy->id = message->id;
	copy->lines = g_strdupv(message->lines);
	return copy;
}

void
lf_quest_message_free(LfQuestMessage *message)
{
	if (message == NULL)
		return;
	g_strfreev(message->lines);
	g_free(message);
}

/* a "<--->" line (Daggerfall Unity tests Contains) separates variants */
static gboolean
is_variant_separator(const gchar *line)
{
	return strstr(line, "<--->") != NULL;
}

guint
lf_quest_message_get_variant_count(const LfQuestMessage *message)
{
	guint count;
	guint i;

	g_return_val_if_fail(message != NULL, 0);

	count = 1;
	for (i = 0; message->lines != NULL && message->lines[i] != NULL; i++) {
		if (is_variant_separator(message->lines[i]))
			count++;
	}
	return count;
}

gchar **
lf_quest_message_get_variant(
	const LfQuestMessage *message,
	guint                 variant
){
	g_autoptr(GPtrArray) lines = NULL;
	guint current;
	guint i;

	g_return_val_if_fail(message != NULL, NULL);

	if (variant >= lf_quest_message_get_variant_count(message))
		return NULL;

	lines = g_ptr_array_new_with_free_func(g_free);
	current = 0;
	for (i = 0; message->lines != NULL && message->lines[i] != NULL; i++) {
		if (is_variant_separator(message->lines[i])) {
			current++;
			continue;
		}
		if (current == variant)
			g_ptr_array_add(lines, g_strdup(message->lines[i]));
	}
	g_ptr_array_add(lines, NULL);
	return (gchar **)g_ptr_array_free(g_steal_pointer(&lines), FALSE);
}

/* --- LfQuest --- */

static void
lf_quest_finalize(GObject *object)
{
	LfQuest *self;

	self = LF_QUEST(object);
	g_free(self->name);
	g_free(self->display_name);
	g_hash_table_unref(self->message_ids);
	g_ptr_array_unref(self->messages);
	g_hash_table_unref(self->resource_names);
	g_ptr_array_unref(self->resources);
	g_hash_table_unref(self->task_names);
	g_ptr_array_unref(self->tasks);
	g_ptr_array_unref(self->task_actions);
	g_ptr_array_unref(self->actions);
	g_ptr_array_unref(self->warnings);

	G_OBJECT_CLASS(lf_quest_parent_class)->finalize(object);
}

static void
lf_quest_class_init(LfQuestClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_quest_finalize;
}

static void
lf_quest_init(LfQuest *self)
{
	self->messages = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_message_free);
	self->message_ids = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->resources = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_resource_free);
	self->resource_names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->tasks = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_task_free);
	self->task_names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->task_actions = g_ptr_array_new_with_free_func((GDestroyNotify)g_array_unref);
	self->actions = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_action_free);
	self->warnings = g_ptr_array_new_null_terminated(0, g_free, TRUE);
}

LfQuest *
lf_quest_new(
	const gchar       *name,
	LfQuestSourceKind  source
){
	LfQuest *self;

	g_return_val_if_fail(name != NULL, NULL);

	self = (LfQuest *)g_object_new(LF_TYPE_QUEST, NULL);
	self->name = g_strdup(name);
	self->source = source;
	return self;
}

const gchar *
lf_quest_get_name(LfQuest *self)
{
	g_return_val_if_fail(LF_IS_QUEST(self), NULL);
	return self->name;
}

LfQuestSourceKind
lf_quest_get_source(LfQuest *self)
{
	g_return_val_if_fail(LF_IS_QUEST(self), LF_QUEST_SOURCE_BUILDER);
	return self->source;
}

const gchar *
lf_quest_get_display_name(LfQuest *self)
{
	g_return_val_if_fail(LF_IS_QUEST(self), NULL);
	return self->display_name;
}

void
lf_quest_set_display_name(
	LfQuest     *self,
	const gchar *display_name
){
	g_return_if_fail(LF_IS_QUEST(self));

	g_free(self->display_name);
	self->display_name = g_strdup(display_name);
}

gint
lf_quest_get_faction_id(LfQuest *self)
{
	g_return_val_if_fail(LF_IS_QUEST(self), 0);
	return self->faction_id;
}

void
lf_quest_set_faction_id(
	LfQuest *self,
	gint     faction_id
){
	g_return_if_fail(LF_IS_QUEST(self));
	self->faction_id = faction_id;
}

/* --- messages --- */

gboolean
lf_quest_add_message(
	LfQuest             *self,
	guint                id,
	const gchar * const *lines
){
	LfQuestMessage *message;

	g_return_val_if_fail(LF_IS_QUEST(self), FALSE);

	if (g_hash_table_contains(self->message_ids, GUINT_TO_POINTER(id)))
		return FALSE;

	message = g_new0(LfQuestMessage, 1);
	message->id = id;
	message->lines = lines != NULL ? g_strdupv((gchar **)lines) : g_new0(gchar *, 1);
	g_ptr_array_add(self->messages, message);
	g_hash_table_insert(self->message_ids, GUINT_TO_POINTER(id), message);
	return TRUE;
}

void
lf_quest_set_message(
	LfQuest             *self,
	guint                id,
	const gchar * const *lines
){
	LfQuestMessage *message;

	g_return_if_fail(LF_IS_QUEST(self));

	message = (LfQuestMessage *)g_hash_table_lookup(self->message_ids, GUINT_TO_POINTER(id));
	if (message == NULL) {
		lf_quest_add_message(self, id, lines);
		return;
	}
	g_strfreev(message->lines);
	message->lines = lines != NULL ? g_strdupv((gchar **)lines) : g_new0(gchar *, 1);
}

const LfQuestMessage *
lf_quest_get_message(
	LfQuest *self,
	guint    id
){
	g_return_val_if_fail(LF_IS_QUEST(self), NULL);
	return (const LfQuestMessage *)g_hash_table_lookup(self->message_ids, GUINT_TO_POINTER(id));
}

guint
lf_quest_get_message_count(LfQuest *self)
{
	g_return_val_if_fail(LF_IS_QUEST(self), 0);
	return self->messages->len;
}

const LfQuestMessage *
lf_quest_get_message_at(
	LfQuest *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_QUEST(self), NULL);

	if (index >= self->messages->len)
		return NULL;
	return (const LfQuestMessage *)g_ptr_array_index(self->messages, index);
}

/* --- resources --- */

gint
lf_quest_add_resource(
	LfQuest                *self,
	const LfQuestResource  *resource,
	GError                **error
){
	g_autofree gchar *bare = NULL;
	LfQuestResource *copy;

	g_return_val_if_fail(LF_IS_QUEST(self), -1);
	g_return_val_if_fail(resource != NULL, -1);

	if (resource->name == NULL || resource->name[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "quest %s: a resource has no name", self->name);
		return -1;
	}
	if ((guint)resource->kind > (guint)LF_QUEST_RESOURCE_CLOCK) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "quest %s: resource %s has an invalid kind %d",
		            self->name, resource->name, (gint)resource->kind);
		return -1;
	}
	bare = lf_quest_symbol_strip(resource->name);
	if (bare[0] == '\0' || g_hash_table_contains(self->resource_names, bare)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "quest %s: duplicate or empty resource name '%s'",
		            self->name, resource->name);
		return -1;
	}

	copy = lf_quest_resource_copy(resource);
	g_free(copy->name);
	copy->name = g_strdup(bare);
	copy->hash = lf_quest_symbol_hash(bare);
	copy->index = self->resources->len;
	g_ptr_array_add(self->resources, copy);
	g_hash_table_insert(self->resource_names, g_steal_pointer(&bare),
	                    GUINT_TO_POINTER(copy->index + 1));
	return (gint)copy->index;
}

guint
lf_quest_get_resource_count(LfQuest *self)
{
	g_return_val_if_fail(LF_IS_QUEST(self), 0);
	return self->resources->len;
}

const LfQuestResource *
lf_quest_get_resource(
	LfQuest *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_QUEST(self), NULL);

	if (index >= self->resources->len)
		return NULL;
	return (const LfQuestResource *)g_ptr_array_index(self->resources, index);
}

gint
lf_quest_find_resource(
	LfQuest     *self,
	const gchar *name
){
	g_autofree gchar *bare = NULL;

	g_return_val_if_fail(LF_IS_QUEST(self), -1);
	g_return_val_if_fail(name != NULL, -1);

	bare = lf_quest_symbol_strip(name);
	return GPOINTER_TO_INT(g_hash_table_lookup(self->resource_names, bare)) - 1;
}

guint
lf_quest_count_resources(
	LfQuest             *self,
	LfQuestResourceKind  kind
){
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST(self), 0);

	count = 0;
	for (i = 0; i < self->resources->len; i++) {
		const LfQuestResource *resource;

		resource = (const LfQuestResource *)g_ptr_array_index(self->resources, i);
		if (resource->kind == kind)
			count++;
	}
	return count;
}

/* --- tasks --- */

gint
lf_quest_add_task(
	LfQuest          *self,
	const gchar      *name,
	LfQuestTaskKind   kind,
	gint              global_var,
	GError          **error
){
	g_autofree gchar *bare = NULL;
	LfQuestTask *task;

	g_return_val_if_fail(LF_IS_QUEST(self), -1);
	g_return_val_if_fail(name != NULL, -1);

	bare = lf_quest_symbol_strip(name);
	if (bare[0] == '\0' || g_hash_table_contains(self->task_names, bare)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "quest %s: duplicate or empty task name '%s'", self->name, name);
		return -1;
	}
	if ((kind == LF_QUEST_TASK_GLOBAL_VAR) !=
	    (global_var >= 0 && global_var < LF_QUEST_GLOBAL_VAR_COUNT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "quest %s: task '%s' has global variable %d (kind %s)",
		            self->name, name, global_var,
		            lf_enum_to_nick(LF_TYPE_QUEST_TASK_KIND, (gint)kind));
		return -1;
	}

	task = g_new0(LfQuestTask, 1);
	task->index = self->tasks->len;
	task->name = g_strdup(bare);
	task->hash = lf_quest_symbol_hash(bare);
	task->kind = kind;
	task->target = -1;
	task->global_var = kind == LF_QUEST_TASK_GLOBAL_VAR ? global_var : -1;
	task->qbn_state = -1;
	g_ptr_array_add(self->tasks, task);
	g_ptr_array_add(self->task_actions, g_array_new(FALSE, FALSE, sizeof(guint)));
	g_hash_table_insert(self->task_names, g_steal_pointer(&bare),
	                    GUINT_TO_POINTER(task->index + 1));
	return (gint)task->index;
}

void
lf_quest_set_task_kind(
	LfQuest         *self,
	guint            task,
	LfQuestTaskKind  kind
){
	LfQuestTask *record;

	g_return_if_fail(LF_IS_QUEST(self));
	g_return_if_fail(task < self->tasks->len);

	record = (LfQuestTask *)g_ptr_array_index(self->tasks, task);
	if (record->global_var >= 0)
		return;     /* a global link stays a global link */
	g_return_if_fail(kind != LF_QUEST_TASK_GLOBAL_VAR);
	record->kind = kind;
}

void
lf_quest_set_task_target(
	LfQuest *self,
	guint    task,
	guint    target
){
	LfQuestTask *record;

	g_return_if_fail(LF_IS_QUEST(self));
	g_return_if_fail(task < self->tasks->len);
	g_return_if_fail(target < self->tasks->len);

	record = (LfQuestTask *)g_ptr_array_index(self->tasks, task);
	record->target = (gint)target;
}

void
lf_quest_set_task_qbn_state(
	LfQuest *self,
	guint    task,
	gint     state
){
	LfQuestTask *record;

	g_return_if_fail(LF_IS_QUEST(self));
	g_return_if_fail(task < self->tasks->len);

	record = (LfQuestTask *)g_ptr_array_index(self->tasks, task);
	record->qbn_state = state;
}

guint
lf_quest_get_task_count(LfQuest *self)
{
	g_return_val_if_fail(LF_IS_QUEST(self), 0);
	return self->tasks->len;
}

const LfQuestTask *
lf_quest_get_task(
	LfQuest *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_QUEST(self), NULL);

	if (index >= self->tasks->len)
		return NULL;
	return (const LfQuestTask *)g_ptr_array_index(self->tasks, index);
}

gint
lf_quest_find_task(
	LfQuest     *self,
	const gchar *name
){
	g_autofree gchar *bare = NULL;

	g_return_val_if_fail(LF_IS_QUEST(self), -1);
	g_return_val_if_fail(name != NULL, -1);

	bare = lf_quest_symbol_strip(name);
	return GPOINTER_TO_INT(g_hash_table_lookup(self->task_names, bare)) - 1;
}

guint
lf_quest_get_task_action_count(
	LfQuest *self,
	guint    task
){
	g_return_val_if_fail(LF_IS_QUEST(self), 0);

	if (task >= self->task_actions->len)
		return 0;
	return ((GArray *)g_ptr_array_index(self->task_actions, task))->len;
}

const LfQuestAction *
lf_quest_get_task_action(
	LfQuest *self,
	guint    task,
	guint    n
){
	GArray *list;

	g_return_val_if_fail(LF_IS_QUEST(self), NULL);

	if (task >= self->task_actions->len)
		return NULL;
	list = (GArray *)g_ptr_array_index(self->task_actions, task);
	if (n >= list->len)
		return NULL;
	return lf_quest_get_action(self, g_array_index(list, guint, n));
}

gint
lf_quest_get_headless_task(LfQuest *self)
{
	guint i;

	g_return_val_if_fail(LF_IS_QUEST(self), -1);

	for (i = 0; i < self->tasks->len; i++) {
		const LfQuestTask *task;

		task = (const LfQuestTask *)g_ptr_array_index(self->tasks, i);
		if (task->kind == LF_QUEST_TASK_HEADLESS)
			return (gint)i;
	}
	return -1;
}

/* --- actions --- */

/*
 * Checks one argument against a schema slot.  Resource arguments must
 * name a resource of the argument's kind; a "resource" slot accepts
 * any resource kind; optional slots accept NONE.
 */
static gboolean
check_arg(
	LfQuest           *self,
	const LfQuestArg  *arg,
	LfQuestArgKind     expected,
	gboolean           optional,
	guint              slot,
	LfQuestOp          op,
	GError           **error
){
	const gchar *op_name;

	op_name = lf_quest_op_get_name(op);
	if (arg->kind == LF_QUEST_ARG_NONE) {
		if (optional)
			return TRUE;
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "quest %s: %s argument %u is required", self->name, op_name, slot);
		return FALSE;
	}

	if (expected == LF_QUEST_ARG_RESOURCE) {
		if (arg->kind < LF_QUEST_ARG_PLACE || arg->kind > LF_QUEST_ARG_CLOCK)
			goto wrong_kind;
	} else if (arg->kind != expected) {
		goto wrong_kind;
	}

	switch (arg->kind) {
	case LF_QUEST_ARG_TASK:
		if (arg->index < 0 || (guint)arg->index >= self->tasks->len) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "quest %s: %s argument %u names task %d of %u",
			            self->name, op_name, slot, arg->index, self->tasks->len);
			return FALSE;
		}
		break;
	case LF_QUEST_ARG_PLACE:
	case LF_QUEST_ARG_PERSON:
	case LF_QUEST_ARG_ITEM:
	case LF_QUEST_ARG_FOE:
	case LF_QUEST_ARG_CLOCK: {
		const LfQuestResource *resource;

		if (arg->index < 0 || (guint)arg->index >= self->resources->len) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "quest %s: %s argument %u names resource %d of %u",
			            self->name, op_name, slot, arg->index, self->resources->len);
			return FALSE;
		}
		resource = (const LfQuestResource *)g_ptr_array_index(self->resources, arg->index);
		if (lf_quest_arg_kind_for_resource(resource->kind) != arg->kind) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "quest %s: %s argument %u names %s '%s' as a %s",
			            self->name, op_name, slot,
			            lf_enum_to_nick(LF_TYPE_QUEST_RESOURCE_KIND, (gint)resource->kind),
			            resource->name,
			            lf_enum_to_nick(LF_TYPE_QUEST_ARG_KIND, (gint)arg->kind));
			return FALSE;
		}
		break;
	}
	case LF_QUEST_ARG_STRING:
		if (arg->text == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "quest %s: %s argument %u is a string without text",
			            self->name, op_name, slot);
			return FALSE;
		}
		break;
	default:
		break;
	}
	return TRUE;

wrong_kind:
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "quest %s: %s argument %u is a %s, expected %s",
	            self->name, op_name, slot,
	            lf_enum_to_nick(LF_TYPE_QUEST_ARG_KIND, (gint)arg->kind),
	            lf_enum_to_nick(LF_TYPE_QUEST_ARG_KIND, (gint)expected));
	return FALSE;
}

gint
lf_quest_add_action(
	LfQuest           *self,
	guint              task,
	LfQuestOp          op,
	guint              message,
	const LfQuestArg  *args,
	guint              n_args,
	GError           **error
){
	const LfQuestOpInfo *info;
	LfQuestAction *action;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST(self), -1);
	g_return_val_if_fail(n_args == 0 || args != NULL, -1);

	info = lf_quest_op_get_info(op);
	if (info == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "quest %s: invalid opcode %d", self->name, (gint)op);
		return -1;
	}
	if (task >= self->tasks->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "quest %s: %s added to task %u of %u",
		            self->name, info->name, task, self->tasks->len);
		return -1;
	}
	if (info->variadic ? n_args < info->n_params : n_args != info->n_params) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "quest %s: %s takes %s%u arguments, got %u", self->name,
		            info->name, info->variadic ? "at least " : "", info->n_params, n_args);
		return -1;
	}
	for (i = 0; i < n_args; i++) {
		guint slot;

		/* the last parameter of a variadic opcode repeats */
		slot = i < info->n_params ? i : info->n_params - 1;
		if (!check_arg(self, &args[i], info->kinds[slot],
		               info->optional[slot], i, op, error))
			return -1;
	}

	action = g_new0(LfQuestAction, 1);
	action->index = self->actions->len;
	action->op = op;
	action->task = task;
	action->message = message;
	action->n_args = n_args;
	action->args = g_new0(LfQuestArg, n_args > 0 ? n_args : 1);
	for (i = 0; i < n_args; i++) {
		action->args[i] = args[i];
		action->args[i].text = g_strdup(args[i].text);
	}
	action->qbn_opcode = -1;
	action->qbn_record = -1;
	g_ptr_array_add(self->actions, action);
	g_array_append_val((GArray *)g_ptr_array_index(self->task_actions, task), action->index);
	return (gint)action->index;
}

void
lf_quest_set_action_origin(
	LfQuest     *self,
	guint        action,
	gint         qbn_opcode,
	gint         qbn_record,
	const gchar *source
){
	LfQuestAction *record;

	g_return_if_fail(LF_IS_QUEST(self));
	g_return_if_fail(action < self->actions->len);

	record = (LfQuestAction *)g_ptr_array_index(self->actions, action);
	record->qbn_opcode = qbn_opcode;
	record->qbn_record = qbn_record;
	g_free(record->source);
	record->source = g_strdup(source);
}

guint
lf_quest_get_action_count(LfQuest *self)
{
	g_return_val_if_fail(LF_IS_QUEST(self), 0);
	return self->actions->len;
}

const LfQuestAction *
lf_quest_get_action(
	LfQuest *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_QUEST(self), NULL);

	if (index >= self->actions->len)
		return NULL;
	return (const LfQuestAction *)g_ptr_array_index(self->actions, index);
}

/* --- diagnostics --- */

void
lf_quest_add_warning(
	LfQuest     *self,
	const gchar *warning
){
	g_return_if_fail(LF_IS_QUEST(self));
	g_return_if_fail(warning != NULL);

	g_ptr_array_add(self->warnings, g_strdup(warning));
}

const gchar * const *
lf_quest_get_warnings(LfQuest *self)
{
	static const gchar * const none[] = { NULL };

	g_return_val_if_fail(LF_IS_QUEST(self), NULL);

	/* an empty null-terminated GPtrArray may not have allocated pdata */
	if (self->warnings->len == 0 || self->warnings->pdata == NULL)
		return none;
	return (const gchar * const *)self->warnings->pdata;
}

/* --- dump --- */

static void
dump_resource(
	GString               *out,
	const LfQuestResource *r
){
	g_string_append_printf(out, "  [%u] %s %s", r->index,
	                       lf_enum_to_nick(LF_TYPE_QUEST_RESOURCE_KIND, (gint)r->kind),
	                       r->name);
	switch (r->kind) {
	case LF_QUEST_RESOURCE_PLACE:
		g_string_append_printf(out, " scope=%s p1=%d p2=%d p3=%d",
		                       lf_enum_to_nick(LF_TYPE_QUEST_PLACE_SCOPE, (gint)r->place_scope),
		                       r->place_p1, r->place_p2, r->place_p3);
		if (r->place_site != NULL)
			g_string_append_printf(out, " site=%s", r->place_site);
		break;
	case LF_QUEST_RESOURCE_PERSON:
		g_string_append_printf(out, " group=%d faction=%d gender=%s face=%d locality=%s",
		                       r->person_group, r->person_faction,
		                       lf_enum_to_nick(LF_TYPE_QUEST_GENDER, (gint)r->person_gender),
		                       r->person_face,
		                       lf_enum_to_nick(LF_TYPE_QUEST_LOCALITY, (gint)r->person_locality));
		if (r->person_individual != NULL)
			g_string_append_printf(out, " named=%s", r->person_individual);
		if (r->person_at_home)
			g_string_append(out, " at-home");
		break;
	case LF_QUEST_RESOURCE_ITEM:
		g_string_append_printf(out, " kind=%s group=%d subgroup=%d",
		                       lf_enum_to_nick(LF_TYPE_QUEST_ITEM_KIND, (gint)r->item_kind),
		                       r->item_group, r->item_subgroup);
		if (r->item_kind == LF_QUEST_ITEM_GOLD)
			g_string_append_printf(out, " gold=%d..%d", r->gold_min, r->gold_max);
		if (r->item_name != NULL)
			g_string_append_printf(out, " name=%s", r->item_name);
		if (r->item_artifact)
			g_string_append(out, " artifact");
		break;
	case LF_QUEST_RESOURCE_FOE:
		g_string_append_printf(out, " type=%d count=%d", r->foe_type, r->foe_count);
		break;
	case LF_QUEST_RESOURCE_CLOCK:
		g_string_append_printf(out, " flags=0x%x type=%u values=%u min=%ds max=%ds",
		                       r->clock_flags, r->clock_type, r->clock_n_values,
		                       r->clock_min_seconds, r->clock_max_seconds);
		break;
	default:
		break;
	}
	if (r->info_message != 0)
		g_string_append_printf(out, " info=%u", r->info_message);
	if (r->used_message != 0)
		g_string_append_printf(out, " used=%u", r->used_message);
	if (r->rumors_message != 0)
		g_string_append_printf(out, " rumors=%u", r->rumors_message);
	g_string_append_c(out, '\n');
}

static void
dump_action(
	LfQuest             *self,
	GString             *out,
	const LfQuestAction *a
){
	guint i;

	g_string_append_printf(out, "    %s", lf_quest_op_get_name(a->op));
	for (i = 0; i < a->n_args; i++) {
		const LfQuestArg *arg;

		arg = &a->args[i];
		g_string_append_c(out, ' ');
		if (arg->flags & LF_QUEST_ARG_FLAG_OR)
			g_string_append(out, "or:");
		if (arg->flags & LF_QUEST_ARG_FLAG_NEGATED)
			g_string_append(out, "not:");
		switch (arg->kind) {
		case LF_QUEST_ARG_NONE:
			g_string_append(out, "-");
			break;
		case LF_QUEST_ARG_TASK:
			g_string_append_printf(out, "task:%s",
			                       lf_quest_get_task(self, (guint)arg->index)->name);
			break;
		case LF_QUEST_ARG_INT:
			g_string_append_printf(out, "%" G_GINT64_FORMAT, arg->value);
			break;
		case LF_QUEST_ARG_STRING:
			g_string_append_printf(out, "\"%s\"", arg->text);
			break;
		default:
			g_string_append_printf(out, "%s:%s",
			                       lf_enum_to_nick(LF_TYPE_QUEST_ARG_KIND, (gint)arg->kind),
			                       lf_quest_get_resource(self, (guint)arg->index)->name);
			break;
		}
	}
	if (a->message != 0)
		g_string_append_printf(out, " message=%u", a->message);
	g_string_append_c(out, '\n');
}

gchar *
lf_quest_dump(LfQuest *self)
{
	GString *out;
	guint i;
	guint n;

	g_return_val_if_fail(LF_IS_QUEST(self), NULL);

	out = g_string_new(NULL);
	g_string_append_printf(out, "quest %s (%s)", self->name,
	                       lf_enum_to_nick(LF_TYPE_QUEST_SOURCE_KIND, (gint)self->source));
	if (self->display_name != NULL)
		g_string_append_printf(out, " \"%s\"", self->display_name);
	g_string_append_printf(out, ": %u messages, %u resources, %u tasks, %u actions\n",
	                       self->messages->len, self->resources->len,
	                       self->tasks->len, self->actions->len);
	g_string_append(out, "resources:\n");
	for (i = 0; i < self->resources->len; i++)
		dump_resource(out, (const LfQuestResource *)g_ptr_array_index(self->resources, i));
	g_string_append(out, "tasks:\n");
	for (i = 0; i < self->tasks->len; i++) {
		const LfQuestTask *task;

		task = (const LfQuestTask *)g_ptr_array_index(self->tasks, i);
		g_string_append_printf(out, "  [%u] %s %s", i, task->name,
		                       lf_enum_to_nick(LF_TYPE_QUEST_TASK_KIND, (gint)task->kind));
		if (task->target >= 0)
			g_string_append_printf(out, " until=%s",
			                       lf_quest_get_task(self, (guint)task->target)->name);
		if (task->global_var >= 0)
			g_string_append_printf(out, " global=%d", task->global_var);
		g_string_append_c(out, '\n');
		for (n = 0; n < lf_quest_get_task_action_count(self, i); n++)
			dump_action(self, out, lf_quest_get_task_action(self, i, n));
	}
	return g_string_free(out, FALSE);
}
