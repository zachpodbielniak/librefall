/*
 * lf-user-macro.c - the player's macros and the book that keeps them
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Macros are immutable records; the book keeps one array per scope and
 * a counter per scope for new ids, so an edited macro keeps its id (and
 * the action bar slots that name it) while its content changes.  The
 * account file is YAML (yaml-glib's parser and generator).
 */

#include "librefall.h"

#include <libregnum.h>
#include <string.h>
#include <yaml-glib.h>

#define SCOPE_COUNT (2)

static const gchar *const known_runtimes[] = { "lua", "python", "pygobject", "js", "c", NULL };

gboolean
lf_user_macro_runtime_is_known(const gchar *runtime)
{
	return runtime != NULL && g_strv_contains(known_runtimes, runtime);
}

/* --- one macro --- */

struct _LfUserMacro {
	gint              ref_count;
	gchar            *id;
	gchar            *name;
	gchar            *icon;
	gchar            *body;
	gchar            *runtime;
	LfUserMacroScope  scope;
};

static LfUserMacro *
macro_new(
	LfUserMacroScope  scope,
	const gchar      *id,
	const gchar      *name,
	const gchar      *icon,
	const gchar      *body,
	const gchar      *runtime
){
	LfUserMacro *macro;

	macro = g_new0(LfUserMacro, 1);
	macro->ref_count = 1;
	macro->scope = scope;
	macro->id = g_strdup(id);
	macro->name = g_strdup(name);
	macro->icon = icon != NULL && *icon != '\0' ? g_strdup(icon) : NULL;
	macro->body = g_strdup(body != NULL ? body : "");
	macro->runtime = g_strdup(runtime != NULL && *runtime != '\0' ? runtime : LF_USER_MACRO_DEFAULT_RUNTIME);
	return macro;
}

LfUserMacro *
lf_user_macro_ref(LfUserMacro *macro)
{
	g_return_val_if_fail(macro != NULL, NULL);
	g_atomic_int_inc(&macro->ref_count);
	return macro;
}

void
lf_user_macro_unref(LfUserMacro *macro)
{
	g_return_if_fail(macro != NULL);
	if (!g_atomic_int_dec_and_test(&macro->ref_count))
		return;
	g_free(macro->id);
	g_free(macro->name);
	g_free(macro->icon);
	g_free(macro->body);
	g_free(macro->runtime);
	g_free(macro);
}

G_DEFINE_BOXED_TYPE(LfUserMacro, lf_user_macro, lf_user_macro_ref, lf_user_macro_unref)

const gchar *
lf_user_macro_get_id(const LfUserMacro *macro)
{
	g_return_val_if_fail(macro != NULL, NULL);
	return macro->id;
}

const gchar *
lf_user_macro_get_name(const LfUserMacro *macro)
{
	g_return_val_if_fail(macro != NULL, NULL);
	return macro->name;
}

const gchar *
lf_user_macro_get_icon(const LfUserMacro *macro)
{
	g_return_val_if_fail(macro != NULL, NULL);
	return macro->icon;
}

const gchar *
lf_user_macro_get_body(const LfUserMacro *macro)
{
	g_return_val_if_fail(macro != NULL, NULL);
	return macro->body;
}

const gchar *
lf_user_macro_get_runtime(const LfUserMacro *macro)
{
	g_return_val_if_fail(macro != NULL, NULL);
	return macro->runtime;
}

LfUserMacroScope
lf_user_macro_get_scope(const LfUserMacro *macro)
{
	g_return_val_if_fail(macro != NULL, LF_USER_MACRO_SCOPE_CHARACTER);
	return macro->scope;
}

/* --- the book --- */

struct _LfUserMacroBook {
	GObject    parent_instance;
	GPtrArray *macros[SCOPE_COUNT];   /* LfUserMacro */
	guint      next[SCOPE_COUNT];
};

G_DEFINE_FINAL_TYPE(LfUserMacroBook, lf_user_macro_book, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_user_macro_book_finalize(GObject *object)
{
	LfUserMacroBook *self;
	guint s;

	self = LF_USER_MACRO_BOOK(object);
	for (s = 0; s < SCOPE_COUNT; s++)
		g_ptr_array_unref(self->macros[s]);
	G_OBJECT_CLASS(lf_user_macro_book_parent_class)->finalize(object);
}

static void
lf_user_macro_book_class_init(LfUserMacroBookClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_user_macro_book_finalize;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lf_user_macro_book_init(LfUserMacroBook *self)
{
	guint s;

	for (s = 0; s < SCOPE_COUNT; s++) {
		self->macros[s] = g_ptr_array_new_with_free_func((GDestroyNotify)lf_user_macro_unref);
		self->next[s] = 1;
	}
}

LfUserMacroBook *
lf_user_macro_book_new(void)
{
	return (LfUserMacroBook *)g_object_new(LF_TYPE_USER_MACRO_BOOK, NULL);
}

static GPtrArray *
scope_array(
	LfUserMacroBook  *self,
	LfUserMacroScope  scope
){
	return self->macros[scope == LF_USER_MACRO_SCOPE_ACCOUNT ? 1 : 0];
}

static guint *
scope_next(
	LfUserMacroBook  *self,
	LfUserMacroScope  scope
){
	return &self->next[scope == LF_USER_MACRO_SCOPE_ACCOUNT ? 1 : 0];
}

static gchar
scope_prefix(LfUserMacroScope scope)
{
	return scope == LF_USER_MACRO_SCOPE_ACCOUNT ? 'a' : 'c';
}

/* the index of @id in @array, -1 */
static gint
index_of_id(
	GPtrArray   *array,
	const gchar *id
){
	guint i;

	for (i = 0; id != NULL && i < array->len; i++) {
		if (strcmp(((LfUserMacro *)g_ptr_array_index(array, i))->id, id) == 0)
			return (gint)i;
	}
	return -1;
}

/* the index of @name in @array (case-insensitive), -1 */
static gint
index_of_name(
	GPtrArray   *array,
	const gchar *name
){
	g_autofree gchar *folded = NULL;
	guint i;

	if (name == NULL)
		return -1;
	folded = g_utf8_casefold(name, -1);
	for (i = 0; i < array->len; i++) {
		g_autofree gchar *other = NULL;

		other = g_utf8_casefold(((LfUserMacro *)g_ptr_array_index(array, i))->name, -1);
		if (strcmp(other, folded) == 0)
			return (gint)i;
	}
	return -1;
}

static void
emit_changed(
	LfUserMacroBook *self,
	const gchar     *id
){
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0, id);
}

/*
 * validate:
 * The cleaned name, or NULL with an error: name length and uniqueness
 * in the scope (except @self_id), body size and encoding, runtime.
 */
static gchar *
validate(
	GPtrArray    *array,
	const gchar  *self_id,
	const gchar  *name,
	const gchar  *body,
	const gchar  *runtime,
	GError      **error
){
	g_autofree gchar *clean = NULL;
	gint other;

	clean = g_strstrip(g_strdup(name != NULL ? name : ""));
	if (*clean == '\0' || !g_utf8_validate(clean, -1, NULL) ||
	    g_utf8_strlen(clean, -1) > LF_USER_MACRO_NAME_MAX || strchr(clean, '\n') != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "a macro needs a one-line name of 1 to %d characters", LF_USER_MACRO_NAME_MAX);
		return NULL;
	}
	other = index_of_name(array, clean);
	if (other >= 0 && g_strcmp0(((LfUserMacro *)g_ptr_array_index(array, other))->id, self_id) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "another macro is called '%s'", clean);
		return NULL;
	}
	if (body == NULL || strlen(body) > LF_USER_MACRO_BODY_MAX || !g_utf8_validate(body, -1, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "a macro's body is UTF-8 text of at most %d bytes", LF_USER_MACRO_BODY_MAX);
		return NULL;
	}
	if (runtime != NULL && *runtime != '\0' && !lf_user_macro_runtime_is_known(runtime)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "unknown macro runtime '%s' (lua, python, pygobject, js or c)", runtime);
		return NULL;
	}
	return g_steal_pointer(&clean);
}

guint
lf_user_macro_book_get_count(
	LfUserMacroBook  *self,
	LfUserMacroScope  scope
){
	g_return_val_if_fail(LF_IS_USER_MACRO_BOOK(self), 0);
	return scope_array(self, scope)->len;
}

LfUserMacro *
lf_user_macro_book_get_nth(
	LfUserMacroBook  *self,
	LfUserMacroScope  scope,
	guint             index
){
	GPtrArray *array;

	g_return_val_if_fail(LF_IS_USER_MACRO_BOOK(self), NULL);
	array = scope_array(self, scope);
	return index < array->len ? (LfUserMacro *)g_ptr_array_index(array, index) : NULL;
}

LfUserMacro *
lf_user_macro_book_get(
	LfUserMacroBook *self,
	const gchar     *id
){
	guint s;

	g_return_val_if_fail(LF_IS_USER_MACRO_BOOK(self), NULL);
	for (s = 0; s < SCOPE_COUNT; s++) {
		gint index;

		index = index_of_id(self->macros[s], id);
		if (index >= 0)
			return (LfUserMacro *)g_ptr_array_index(self->macros[s], index);
	}
	return NULL;
}

LfUserMacro *
lf_user_macro_book_find(
	LfUserMacroBook *self,
	const gchar     *name
){
	g_autofree gchar *clean = NULL;
	guint s;

	g_return_val_if_fail(LF_IS_USER_MACRO_BOOK(self), NULL);
	if (name == NULL)
		return NULL;
	clean = g_strstrip(g_strdup(name));
	for (s = 0; s < SCOPE_COUNT; s++) {
		gint index;

		index = index_of_name(self->macros[s], clean);
		if (index >= 0)
			return (LfUserMacro *)g_ptr_array_index(self->macros[s], index);
	}
	return NULL;
}

LfUserMacro *
lf_user_macro_book_create(
	LfUserMacroBook   *self,
	LfUserMacroScope   scope,
	const gchar       *name,
	const gchar       *icon,
	const gchar       *body,
	const gchar       *runtime,
	GError           **error
){
	g_autofree gchar *clean = NULL;
	g_autofree gchar *id = NULL;
	GPtrArray *array;
	LfUserMacro *macro;
	guint *next;

	g_return_val_if_fail(LF_IS_USER_MACRO_BOOK(self), NULL);

	array = scope_array(self, scope);
	if (array->len >= LF_USER_MACRO_MAX) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "at most %d macros fit there", LF_USER_MACRO_MAX);
		return NULL;
	}
	clean = validate(array, NULL, name, body, runtime, error);
	if (clean == NULL)
		return NULL;

	/* --- a fresh id: the counter skips ids still taken --- */
	next = scope_next(self, scope);
	do {
		g_free(id);
		id = g_strdup_printf("%c%u", scope_prefix(scope), (*next)++);
	} while (lf_user_macro_book_get(self, id) != NULL);

	macro = macro_new(scope, id, clean, icon, body, runtime);
	g_ptr_array_add(array, macro);
	emit_changed(self, macro->id);
	return macro;
}

LfUserMacro *
lf_user_macro_book_update(
	LfUserMacroBook  *self,
	const gchar      *id,
	const gchar      *name,
	const gchar      *icon,
	const gchar      *body,
	const gchar      *runtime,
	GError          **error
){
	g_autofree gchar *clean = NULL;
	LfUserMacro *old;
	LfUserMacro *macro;
	GPtrArray *array;
	gint index;

	g_return_val_if_fail(LF_IS_USER_MACRO_BOOK(self), NULL);

	old = lf_user_macro_book_get(self, id);
	if (old == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is no macro '%s'", id != NULL ? id : "");
		return NULL;
	}
	array = scope_array(self, old->scope);
	clean = validate(array, old->id, name, body, runtime, error);
	if (clean == NULL)
		return NULL;
	index = index_of_id(array, old->id);
	macro = macro_new(old->scope, old->id, clean, icon, body, runtime);
	lf_user_macro_unref((LfUserMacro *)g_ptr_array_index(array, index));
	g_ptr_array_index(array, index) = macro;
	emit_changed(self, macro->id);
	return macro;
}

gboolean
lf_user_macro_book_remove(
	LfUserMacroBook *self,
	const gchar     *id
){
	g_autofree gchar *copy = NULL;
	guint s;

	g_return_val_if_fail(LF_IS_USER_MACRO_BOOK(self), FALSE);
	copy = g_strdup(id);
	for (s = 0; s < SCOPE_COUNT; s++) {
		gint index;

		index = index_of_id(self->macros[s], copy);
		if (index >= 0) {
			g_ptr_array_remove_index(self->macros[s], (guint)index);
			emit_changed(self, copy);
			return TRUE;
		}
	}
	return FALSE;
}

void
lf_user_macro_book_clear(
	LfUserMacroBook  *self,
	LfUserMacroScope  scope
){
	g_return_if_fail(LF_IS_USER_MACRO_BOOK(self));
	g_ptr_array_set_size(scope_array(self, scope), 0);
	*scope_next(self, scope) = 1;
	emit_changed(self, NULL);
}

/* --- states --- */

GVariant *
lf_user_macro_book_save_state(
	LfUserMacroBook  *self,
	LfUserMacroScope  scope
){
	GVariantBuilder macros;
	GPtrArray *array;
	guint i;

	g_return_val_if_fail(LF_IS_USER_MACRO_BOOK(self), NULL);

	array = scope_array(self, scope);
	g_variant_builder_init(&macros, G_VARIANT_TYPE("a(sssss)"));
	for (i = 0; i < array->len; i++) {
		const LfUserMacro *macro;

		macro = (const LfUserMacro *)g_ptr_array_index(array, i);
		g_variant_builder_add(&macros, "(sssss)", macro->id, macro->name,
		                      macro->icon != NULL ? macro->icon : "", macro->body, macro->runtime);
	}
	return g_variant_ref_sink(g_variant_new("(ua(sssss))", *scope_next(self, scope), &macros));
}

/* a staged macro of a restore: checked like a new one, unique ids */
static gboolean
stage_macro(
	GPtrArray         *staged,
	LfUserMacroScope   scope,
	const gchar       *id,
	const gchar       *name,
	const gchar       *icon,
	const gchar       *body,
	const gchar       *runtime,
	GError           **error
){
	g_autofree gchar *clean = NULL;

	if (id == NULL || id[0] != scope_prefix(scope) || id[1] == '\0' || index_of_id(staged, id) >= 0 ||
	    staged->len >= LF_USER_MACRO_MAX) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "macros: a bad or duplicate id '%s'",
		            id != NULL ? id : "");
		return FALSE;
	}
	clean = validate(staged, NULL, name, body, runtime, error);
	if (clean == NULL)
		return FALSE;
	g_ptr_array_add(staged, macro_new(scope, id, clean, icon, body, runtime));
	return TRUE;
}

/* replaces a scope's macros by @staged */
static void
apply_staged(
	LfUserMacroBook  *self,
	LfUserMacroScope  scope,
	GPtrArray        *staged,
	guint             next
){
	GPtrArray *array;

	array = scope_array(self, scope);
	g_ptr_array_set_size(array, 0);
	while (staged->len > 0)
		g_ptr_array_add(array, g_ptr_array_steal_index(staged, 0));
	*scope_next(self, scope) = MAX(next, 1);
	emit_changed(self, NULL);
}

gboolean
lf_user_macro_book_restore_state(
	LfUserMacroBook   *self,
	LfUserMacroScope   scope,
	GVariant          *state,
	GError           **error
){
	g_autoptr(GPtrArray) staged = NULL;
	g_autoptr(GVariantIter) iter = NULL;
	const gchar *id;
	const gchar *name;
	const gchar *icon;
	const gchar *body;
	const gchar *runtime;
	guint32 next;

	g_return_val_if_fail(LF_IS_USER_MACRO_BOOK(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE("(ua(sssss))"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "macros: expected (ua(sssss)), got %s",
		            g_variant_get_type_string(state));
		return FALSE;
	}
	staged = g_ptr_array_new_with_free_func((GDestroyNotify)lf_user_macro_unref);
	g_variant_get(state, "(ua(sssss))", &next, &iter);
	while (g_variant_iter_next(iter, "(&s&s&s&s&s)", &id, &name, &icon, &body, &runtime)) {
		if (!stage_macro(staged, scope, id, name, icon, body, runtime, error))
			return FALSE;
	}
	apply_staged(self, scope, staged, next);
	return TRUE;
}

/* --- the account file --- */

gboolean
lf_user_macro_book_load_file(
	LfUserMacroBook  *self,
	const gchar      *path,
	GError          **error
){
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GPtrArray) staged = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *text = NULL;
	YamlMapping *root;
	YamlSequence *list;
	YamlNode *node;
	gsize length;
	gint64 next;
	guint i;

	g_return_val_if_fail(LF_IS_USER_MACRO_BOOK(self), FALSE);
	g_return_val_if_fail(path != NULL, FALSE);

	staged = g_ptr_array_new_with_free_func((GDestroyNotify)lf_user_macro_unref);
	if (!g_file_get_contents(path, &text, &length, &local)) {
		if (g_error_matches(local, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
			apply_staged(self, LF_USER_MACRO_SCOPE_ACCOUNT, staged, 1);
			return TRUE;
		}
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", path, local->message);
		return FALSE;
	}

	/* --- parse and stage everything first --- */
	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, text, (gssize)length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", path, local->message);
		return FALSE;
	}
	node = yaml_parser_get_root(parser);
	if (node == NULL || yaml_node_get_node_type(node) == YAML_NODE_NULL) {
		apply_staged(self, LF_USER_MACRO_SCOPE_ACCOUNT, staged, 1);
		return TRUE;
	}
	if (yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: expected a mapping", path);
		return FALSE;
	}
	root = yaml_node_get_mapping(node);
	next = yaml_mapping_has_member(root, "next") ? yaml_mapping_get_int_member(root, "next") : 1;
	list = yaml_mapping_has_member(root, "macros") ? yaml_mapping_get_sequence_member(root, "macros") : NULL;
	if (yaml_mapping_has_member(root, "macros") && list == NULL &&
	    yaml_node_get_node_type(yaml_mapping_get_member(root, "macros")) != YAML_NODE_NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: 'macros' is not a sequence", path);
		return FALSE;
	}
	for (i = 0; list != NULL && i < yaml_sequence_get_length(list); i++) {
		YamlNode *element;
		YamlMapping *entry;

		element = yaml_sequence_get_element(list, i);
		if (element == NULL || yaml_node_get_node_type(element) != YAML_NODE_MAPPING) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: macro %u is not a mapping", path, i);
			return FALSE;
		}
		entry = yaml_node_get_mapping(element);
		if (!stage_macro(staged, LF_USER_MACRO_SCOPE_ACCOUNT,
		                 yaml_mapping_get_string_member(entry, "id"),
		                 yaml_mapping_get_string_member(entry, "name"),
		                 yaml_mapping_get_string_member(entry, "icon"),
		                 yaml_mapping_has_member(entry, "body") ?
		                     yaml_mapping_get_string_member(entry, "body") : "",
		                 yaml_mapping_get_string_member(entry, "runtime"), &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", path, local->message);
			return FALSE;
		}
	}
	apply_staged(self, LF_USER_MACRO_SCOPE_ACCOUNT, staged, (guint)CLAMP(next, 1, G_MAXINT));
	return TRUE;
}

gboolean
lf_user_macro_book_save_file(
	LfUserMacroBook  *self,
	const gchar      *path,
	GError          **error
){
	g_autoptr(YamlMapping) root = NULL;
	g_autoptr(YamlSequence) list = NULL;
	g_autoptr(YamlNode) root_node = NULL;
	g_autoptr(YamlGenerator) generator = NULL;
	g_autofree gchar *data = NULL;
	g_autofree gchar *dir = NULL;
	GPtrArray *array;
	gsize length;
	guint i;

	g_return_val_if_fail(LF_IS_USER_MACRO_BOOK(self), FALSE);
	g_return_val_if_fail(path != NULL, FALSE);

	array = scope_array(self, LF_USER_MACRO_SCOPE_ACCOUNT);
	list = yaml_sequence_new();
	for (i = 0; i < array->len; i++) {
		g_autoptr(YamlMapping) entry = NULL;
		g_autoptr(YamlNode) entry_node = NULL;
		const LfUserMacro *macro;

		macro = (const LfUserMacro *)g_ptr_array_index(array, i);
		entry = yaml_mapping_new();
		yaml_mapping_set_string_member(entry, "id", macro->id);
		yaml_mapping_set_string_member(entry, "name", macro->name);
		yaml_mapping_set_string_member(entry, "icon", macro->icon != NULL ? macro->icon : "");
		yaml_mapping_set_string_member(entry, "runtime", macro->runtime);
		yaml_mapping_set_string_member(entry, "body", macro->body);
		entry_node = yaml_node_new_mapping(entry);
		yaml_sequence_add_element(list, entry_node);
	}
	root = yaml_mapping_new();
	yaml_mapping_set_int_member(root, "version", 1);
	yaml_mapping_set_int_member(root, "next", (gint64)*scope_next(self, LF_USER_MACRO_SCOPE_ACCOUNT));
	yaml_mapping_set_sequence_member(root, "macros", list);
	root_node = yaml_node_new_mapping(root);

	generator = yaml_generator_new();
	yaml_generator_set_root(generator, root_node);
	data = yaml_generator_to_data(generator, &length, error);
	if (data == NULL)
		return FALSE;
	/* M22 integration: a write that changes nothing is skipped (a new
	 * game's scope-wide change, every headless agent's start): the file
	 * keeps its time, and an empty book with no file creates none, since
	 * loading the missing file gives the same empty book */
	{
		g_autofree gchar *current = NULL;
		gsize current_length = 0;

		if (g_file_get_contents(path, &current, &current_length, NULL)) {
			if (current_length == length && memcmp(current, data, length) == 0)
				return TRUE;
		} else if (array->len == 0 && *scope_next(self, LF_USER_MACRO_SCOPE_ACCOUNT) <= 1 &&
		           !g_file_test(path, G_FILE_TEST_EXISTS)) {
			return TRUE;
		}
	}
	dir = g_path_get_dirname(path);
	if (g_mkdir_with_parents(dir, 0700) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot create %s", dir);
		return FALSE;
	}
	return g_file_set_contents(path, data, (gssize)length, error);
}
