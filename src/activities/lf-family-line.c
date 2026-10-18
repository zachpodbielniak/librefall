/*
 * lf-family-line.c - the family line: heirs and the family tree
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.9, re-derived from Project Legacy's behaviour (its
 * description, not its code).  The tree file is YAML:
 *
 *   version: 1
 *   members:
 *     - { id: 1, parent: 0, generation: 1, name: "...", race: 0,
 *         gender: 2, career: "...", level: 4, gold: 120, fate: living,
 *         cause: "", heirloom: "" }
 *
 * Loading parses and validates everything before replacing the tree.
 * See docs/activities/family.org.
 */

#include "librefall.h"
#include "activities/lf-activities-private.h"

#include <string.h>

#include <yaml-glib.h>

#define FILE_VERSION (1)

G_DEFINE_ENUM_TYPE(LfFamilyFate, lf_family_fate,
	G_DEFINE_ENUM_VALUE(LF_FAMILY_FATE_LIVING, "living"),
	G_DEFINE_ENUM_VALUE(LF_FAMILY_FATE_DEAD, "dead"),
	G_DEFINE_ENUM_VALUE(LF_FAMILY_FATE_RETIRED, "retired"))

/* =========================================================================
 * LfFamilyMember
 * ========================================================================= */

static LfFamilyMember *
member_new(void)
{
	LfFamilyMember *self;

	self = g_new0(LfFamilyMember, 1);
	self->ref_count = 1;
	return self;
}

LfFamilyMember *
lf_family_member_ref(LfFamilyMember *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_family_member_unref(LfFamilyMember *self)
{
	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->name);
	g_free(self->career);
	g_free(self->cause);
	g_free(self->heirloom);
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfFamilyMember, lf_family_member, lf_family_member_ref, lf_family_member_unref)

gchar *
lf_family_member_get_surname(const LfFamilyMember *self)
{
	const gchar *space;

	g_return_val_if_fail(self != NULL, NULL);
	if (self->name == NULL)
		return g_strdup("");
	space = strrchr(self->name, ' ');
	return g_strdup(space != NULL ? space + 1 : self->name);
}

/* =========================================================================
 * LfFamilyLine
 * ========================================================================= */

struct _LfFamilyLine {
	GObject    parent_instance;

	gchar     *path;      /* nullable */
	GPtrArray *members;   /* LfFamilyMember, by id order */
	guint      next_id;
};

G_DEFINE_FINAL_TYPE(LfFamilyLine, lf_family_line, G_TYPE_OBJECT)

static void
lf_family_line_finalize(GObject *object)
{
	LfFamilyLine *self;

	self = LF_FAMILY_LINE(object);
	g_free(self->path);
	g_ptr_array_unref(self->members);
	G_OBJECT_CLASS(lf_family_line_parent_class)->finalize(object);
}

static void
lf_family_line_class_init(LfFamilyLineClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_family_line_finalize;
}

static void
lf_family_line_init(LfFamilyLine *self)
{
	self->members = g_ptr_array_new_with_free_func((GDestroyNotify)lf_family_member_unref);
	self->next_id = 1;
}

LfFamilyLine *
lf_family_line_new(const gchar *path)
{
	LfFamilyLine *self;

	self = (LfFamilyLine *)g_object_new(LF_TYPE_FAMILY_LINE, NULL);
	self->path = g_strdup(path);
	return self;
}

const gchar *
lf_family_line_get_path(LfFamilyLine *self)
{
	g_return_val_if_fail(LF_IS_FAMILY_LINE(self), NULL);
	return self->path;
}

/* a string member of a YAML mapping, NULL when absent or empty */
static gchar *
yaml_string(
	YamlMapping *mapping,
	const gchar *key
){
	const gchar *value;

	if (!yaml_mapping_has_member(mapping, key))
		return NULL;
	value = yaml_mapping_get_string_member(mapping, key);
	return value != NULL && value[0] != '\0' ? g_strdup(value) : NULL;
}

static gint64
yaml_int(
	YamlMapping *mapping,
	const gchar *key,
	gint64       fallback
){
	return yaml_mapping_has_member(mapping, key) ? yaml_mapping_get_int_member(mapping, key) : fallback;
}

gboolean
lf_family_line_load(
	LfFamilyLine  *self,
	GError       **error
){
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GError) local = NULL;
	g_autoptr(GPtrArray) members = NULL;
	g_autofree gchar *text = NULL;
	YamlMapping *root;
	YamlSequence *list;
	YamlNode *node;
	gsize length;
	guint next_id;
	guint i;

	g_return_val_if_fail(LF_IS_FAMILY_LINE(self), FALSE);

	members = g_ptr_array_new_with_free_func((GDestroyNotify)lf_family_member_unref);
	next_id = 1;
	if (self->path == NULL)
		return TRUE;
	if (!g_file_get_contents(self->path, &text, &length, &local)) {
		if (g_error_matches(local, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
			/* no file: an empty tree */
			g_ptr_array_set_size(self->members, 0);
			self->next_id = 1;
			return TRUE;
		}
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", self->path, local->message);
		return FALSE;
	}

	/* --- parse and validate the whole tree before replacing it --- */
	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, text, (gssize)length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", self->path, local->message);
		return FALSE;
	}
	node = yaml_parser_get_root(parser);
	if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: expected a mapping", self->path);
		return FALSE;
	}
	root = yaml_node_get_mapping(node);
	if (yaml_int(root, "version", 0) != FILE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION, "%s: version %" G_GINT64_FORMAT " is not %d",
		            self->path, yaml_int(root, "version", 0), FILE_VERSION);
		return FALSE;
	}
	list = yaml_mapping_has_member(root, "members") ? yaml_mapping_get_sequence_member(root, "members") : NULL;
	for (i = 0; list != NULL && i < yaml_sequence_get_length(list); i++) {
		g_autofree gchar *fate = NULL;
		YamlMapping *entry;
		LfFamilyMember *m;
		gint value;

		node = yaml_sequence_get_element(list, i);
		entry = node != NULL && yaml_node_get_node_type(node) == YAML_NODE_MAPPING ? yaml_node_get_mapping(node)
		                                                                            : NULL;
		if (entry == NULL || yaml_int(entry, "id", 0) <= 0 || !yaml_mapping_has_member(entry, "name")) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: member %u has no id or name", self->path, i);
			return FALSE;
		}
		fate = yaml_string(entry, "fate");
		if (!lf_enum_from_nick(LF_TYPE_FAMILY_FATE, fate != NULL ? fate : "living", &value)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: member %u: unknown fate \"%s\"", self->path, i,
			            fate);
			return FALSE;
		}
		m = member_new();
		m->id = (guint)yaml_int(entry, "id", 0);
		m->parent = (guint)MAX(0, yaml_int(entry, "parent", 0));
		m->generation = (guint)MAX(1, yaml_int(entry, "generation", 1));
		m->name = yaml_string(entry, "name");
		m->race = (gint)yaml_int(entry, "race", 0);
		m->gender = (gint)yaml_int(entry, "gender", 0);
		m->career = yaml_string(entry, "career");
		m->level = (gint)MAX(1, yaml_int(entry, "level", 1));
		m->gold = (gint)MAX(0, yaml_int(entry, "gold", 0));
		m->fate = (LfFamilyFate)value;
		m->cause = yaml_string(entry, "cause");
		m->heirloom = yaml_string(entry, "heirloom");
		if (m->name == NULL) {
			lf_family_member_unref(m);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: member %u has an empty name", self->path, i);
			return FALSE;
		}
		next_id = MAX(next_id, m->id + 1);
		g_ptr_array_add(members, m);
	}

	g_ptr_array_set_size(self->members, 0);
	for (i = 0; i < members->len; i++)
		g_ptr_array_add(self->members, lf_family_member_ref((LfFamilyMember *)g_ptr_array_index(members, i)));
	self->next_id = next_id;
	return TRUE;
}

gboolean
lf_family_line_save(
	LfFamilyLine  *self,
	GError       **error
){
	g_autoptr(YamlGenerator) generator = NULL;
	g_autoptr(YamlMapping) root = NULL;
	g_autoptr(YamlSequence) list = NULL;
	g_autoptr(YamlNode) root_node = NULL;
	g_autofree gchar *data = NULL;
	g_autofree gchar *dir = NULL;
	gsize length;
	guint i;

	g_return_val_if_fail(LF_IS_FAMILY_LINE(self), FALSE);

	if (self->path == NULL)
		return TRUE;
	list = yaml_sequence_new();
	for (i = 0; i < self->members->len; i++) {
		const LfFamilyMember *m = (const LfFamilyMember *)g_ptr_array_index(self->members, i);
		g_autoptr(YamlMapping) entry = yaml_mapping_new();
		g_autoptr(YamlNode) node = NULL;

		yaml_mapping_set_int_member(entry, "id", m->id);
		yaml_mapping_set_int_member(entry, "parent", m->parent);
		yaml_mapping_set_int_member(entry, "generation", m->generation);
		yaml_mapping_set_string_member(entry, "name", m->name);
		yaml_mapping_set_int_member(entry, "race", m->race);
		yaml_mapping_set_int_member(entry, "gender", m->gender);
		yaml_mapping_set_string_member(entry, "career", m->career != NULL ? m->career : "");
		yaml_mapping_set_int_member(entry, "level", m->level);
		yaml_mapping_set_int_member(entry, "gold", m->gold);
		yaml_mapping_set_string_member(entry, "fate", lf_enum_to_nick(LF_TYPE_FAMILY_FATE, (gint)m->fate));
		yaml_mapping_set_string_member(entry, "cause", m->cause != NULL ? m->cause : "");
		yaml_mapping_set_string_member(entry, "heirloom", m->heirloom != NULL ? m->heirloom : "");
		node = yaml_node_new_mapping(entry);
		yaml_sequence_add_element(list, node);
	}
	root = yaml_mapping_new();
	yaml_mapping_set_int_member(root, "version", FILE_VERSION);
	yaml_mapping_set_sequence_member(root, "members", list);
	root_node = yaml_node_new_mapping(root);
	generator = yaml_generator_new();
	yaml_generator_set_root(generator, root_node);
	data = yaml_generator_to_data(generator, &length, error);
	if (data == NULL)
		return FALSE;
	dir = g_path_get_dirname(self->path);
	if (g_mkdir_with_parents(dir, 0700) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: cannot create the directory", dir);
		return FALSE;
	}
	return g_file_set_contents(self->path, data, (gssize)length, error);
}

GPtrArray *
lf_family_line_get_members(LfFamilyLine *self)
{
	g_return_val_if_fail(LF_IS_FAMILY_LINE(self), NULL);
	return self->members;
}

LfFamilyMember *
lf_family_line_get_member(
	LfFamilyLine *self,
	guint         id
){
	guint i;

	g_return_val_if_fail(LF_IS_FAMILY_LINE(self), NULL);
	for (i = 0; i < self->members->len; i++) {
		LfFamilyMember *m = (LfFamilyMember *)g_ptr_array_index(self->members, i);

		if (m->id == id)
			return m;
	}
	return NULL;
}

LfFamilyMember *
lf_family_line_find_living(
	LfFamilyLine *self,
	const gchar  *name
){
	guint i;

	g_return_val_if_fail(LF_IS_FAMILY_LINE(self), NULL);
	if (name == NULL)
		return NULL;
	for (i = self->members->len; i > 0; i--) {
		LfFamilyMember *m = (LfFamilyMember *)g_ptr_array_index(self->members, i - 1);

		if (m->fate == LF_FAMILY_FATE_LIVING && g_strcmp0(m->name, name) == 0)
			return m;
	}
	return NULL;
}

LfFamilyMember *
lf_family_line_record(
	LfFamilyLine *self,
	const gchar  *name,
	gint          race,
	gint          gender,
	const gchar  *career,
	gint          level,
	gint          gold
){
	LfFamilyMember *m;

	g_return_val_if_fail(LF_IS_FAMILY_LINE(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	m = lf_family_line_find_living(self, name);
	if (m == NULL) {
		m = member_new();
		m->id = self->next_id++;
		m->generation = 1;
		m->name = g_strdup(name);
		m->fate = LF_FAMILY_FATE_LIVING;
		g_ptr_array_add(self->members, m);
	}
	m->race = race;
	m->gender = gender;
	if (career != NULL) {
		g_free(m->career);
		m->career = g_strdup(career);
	}
	m->level = MAX(1, level);
	m->gold = MAX(0, gold);
	return m;
}

gboolean
lf_family_line_end(
	LfFamilyLine  *self,
	guint          id,
	LfFamilyFate   fate,
	const gchar   *cause,
	gint           gold,
	const gchar   *heirloom,
	GError       **error
){
	LfFamilyMember *m;

	g_return_val_if_fail(LF_IS_FAMILY_LINE(self), FALSE);

	if (fate != LF_FAMILY_FATE_DEAD && fate != LF_FAMILY_FATE_RETIRED) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "A story ends in death or retirement.");
		return FALSE;
	}
	m = lf_family_line_get_member(self, id);
	if (m == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "No member %u in the family tree.", id);
		return FALSE;
	}
	if (m->fate != LF_FAMILY_FATE_LIVING) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s's story has already ended.", m->name);
		return FALSE;
	}
	m->fate = fate;
	g_free(m->cause);
	m->cause = g_strdup(cause);
	m->gold = MAX(0, gold);
	g_free(m->heirloom);
	m->heirloom = g_strdup(heirloom);
	return TRUE;
}

LfFamilyMember *
lf_family_line_get_heir(
	LfFamilyLine *self,
	guint         parent
){
	guint i;

	g_return_val_if_fail(LF_IS_FAMILY_LINE(self), NULL);
	if (parent == 0)
		return NULL;
	for (i = 0; i < self->members->len; i++) {
		LfFamilyMember *m = (LfFamilyMember *)g_ptr_array_index(self->members, i);

		if (m->parent == parent)
			return m;
	}
	return NULL;
}

LfFamilyMember *
lf_family_line_make_heir(
	LfFamilyLine  *self,
	guint          parent,
	guint64        seed,
	gint           gold,
	GError       **error
){
	g_autoptr(LfRandom) random = NULL;
	g_autofree gchar *first = NULL;
	g_autofree gchar *surname = NULL;
	LfFamilyMember *p;
	LfFamilyMember *heir;

	g_return_val_if_fail(LF_IS_FAMILY_LINE(self), NULL);

	p = lf_family_line_get_member(self, parent);
	if (p == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "No member %u in the family tree.", parent);
		return NULL;
	}
	if (p->fate == LF_FAMILY_FATE_LIVING) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s still lives; an heir follows a death or retirement.",
		            p->name);
		return NULL;
	}
	if (lf_family_line_get_heir(self, parent) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s has an heir already.", p->name);
		return NULL;
	}

	/* --- the next generation: a new first name, the family's surname --- */
	random = lf_random_new(lf_activities_mix(seed, (guint64)parent, G_GUINT64_CONSTANT(0x68656972)));
	first = lf_activities_invented_name(random, FALSE);
	surname = lf_family_member_get_surname(p);
	heir = member_new();
	heir->id = self->next_id++;
	heir->parent = parent;
	heir->generation = p->generation + 1;
	heir->name = g_strdup_printf("%s %s", first, surname);
	heir->race = p->race;
	heir->gender = lf_random_range(random, 0, 2) == 0 ? LF_MOBILE_GENDER_FEMALE : LF_MOBILE_GENDER_MALE;
	heir->career = g_strdup(p->career);
	heir->level = 1;
	heir->gold = MAX(0, gold);
	heir->fate = LF_FAMILY_FATE_LIVING;
	g_ptr_array_add(self->members, heir);
	return heir;
}

gchar *
lf_family_line_describe(
	LfFamilyLine         *self,
	const LfFamilyMember *member
){
	g_autofree gchar *indent = NULL;
	g_autofree gchar *end = NULL;

	g_return_val_if_fail(LF_IS_FAMILY_LINE(self), NULL);
	g_return_val_if_fail(member != NULL, NULL);

	indent = g_strnfill(MIN(member->generation - 1, 8u) * 2, ' ');
	switch (member->fate) {
	case LF_FAMILY_FATE_DEAD:
		end = g_strdup_printf(" - died%s%s", member->cause != NULL ? ": " : "",
		                      member->cause != NULL ? member->cause : "");
		break;
	case LF_FAMILY_FATE_RETIRED:
		end = g_strdup(" - retired");
		break;
	case LF_FAMILY_FATE_LIVING:
	default:
		end = g_strdup(" - living");
		break;
	}
	return g_strdup_printf("%s%s, %s, level %d%s", indent, member->name,
	                       member->career != NULL ? member->career : "adventurer", member->level, end);
}
