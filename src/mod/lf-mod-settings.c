/*
 * lf-mod-settings.c - per-mod settings: schemas from mod.yaml, values per profile
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.7.  Schemas arrive as the manifest's `settings` field in
 * the shape lrg_mod_manifest_get_extra() gives (YAML scalars are text),
 * so every number and boolean is parsed here.  Values are GVariants of
 * the setting's own type (b, x, d, s).  The file:
 *
 *   version: 1
 *   mods:
 *     builtin-more-gold:
 *       multiplier: "3"
 *
 * Only values that differ from their defaults are written; values of
 * mods without a registered schema are kept as text and written back.
 */

#include "librefall.h"
#include "mod/lf-mod-settings.h"

#include <yaml-glib.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfModSettingKind, lf_mod_setting_kind,
	G_DEFINE_ENUM_VALUE(LF_MOD_SETTING_KIND_BOOL, "bool"),
	G_DEFINE_ENUM_VALUE(LF_MOD_SETTING_KIND_INT, "int"),
	G_DEFINE_ENUM_VALUE(LF_MOD_SETTING_KIND_FLOAT, "float"),
	G_DEFINE_ENUM_VALUE(LF_MOD_SETTING_KIND_STRING, "string"),
	G_DEFINE_ENUM_VALUE(LF_MOD_SETTING_KIND_ENUM, "enum"))

/* =========================================================================
 * LfModSetting
 * ========================================================================= */

struct _LfModSetting {
	gint              ref_count;
	gchar            *name;
	LfModSettingKind  kind;
	gchar            *label;
	gchar            *description;  /* nullable */
	GVariant         *default_value;
	gboolean          has_range;
	gdouble           minimum;
	gdouble           maximum;
	gchar           **choices;      /* enum only */
};

G_DEFINE_BOXED_TYPE(LfModSetting, lf_mod_setting, lf_mod_setting_ref, lf_mod_setting_unref)

LfModSetting *
lf_mod_setting_ref(LfModSetting *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_mod_setting_unref(LfModSetting *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->name);
	g_free(self->label);
	g_free(self->description);
	g_clear_pointer(&self->default_value, g_variant_unref);
	g_strfreev(self->choices);
	g_free(self);
}

const gchar *
lf_mod_setting_get_name(LfModSetting *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->name;
}

LfModSettingKind
lf_mod_setting_get_kind(LfModSetting *self)
{
	g_return_val_if_fail(self != NULL, LF_MOD_SETTING_KIND_STRING);
	return self->kind;
}

const gchar *
lf_mod_setting_get_label(LfModSetting *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->label;
}

const gchar *
lf_mod_setting_get_description(LfModSetting *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->description;
}

GVariant *
lf_mod_setting_get_default(LfModSetting *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->default_value;
}

gboolean
lf_mod_setting_get_range(
	LfModSetting *self,
	gdouble      *out_min,
	gdouble      *out_max
){
	g_return_val_if_fail(self != NULL, FALSE);

	if (out_min != NULL)
		*out_min = self->minimum;
	if (out_max != NULL)
		*out_max = self->maximum;
	return self->has_range;
}

const gchar * const *
lf_mod_setting_get_choices(LfModSetting *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return (const gchar * const *)self->choices;
}

/* --- text <-> numbers --- */

/* YAML's booleans (yes/no/on/off included) */
static gboolean
parse_boolean(
	const gchar *text,
	gboolean    *out
){
	static const gchar *const yes[] = { "true", "yes", "on", "1", NULL };
	static const gchar *const no[] = { "false", "no", "off", "0", NULL };
	guint i;

	for (i = 0; yes[i] != NULL; i++) {
		if (g_ascii_strcasecmp(text, yes[i]) == 0) {
			*out = TRUE;
			return TRUE;
		}
	}
	for (i = 0; no[i] != NULL; i++) {
		if (g_ascii_strcasecmp(text, no[i]) == 0) {
			*out = FALSE;
			return TRUE;
		}
	}
	return FALSE;
}

/* a whole text as a finite double */
static gboolean
parse_number(
	const gchar *text,
	gdouble     *out
){
	gchar *end;
	gdouble value;

	if (text == NULL || *text == '\0')
		return FALSE;
	value = g_ascii_strtod(text, &end);
	while (*end == ' ')
		end++;
	if (*end != '\0' || !isfinite(value))
		return FALSE;
	*out = value;
	return TRUE;
}

/* the range and the choices; @value already has the kind's type */
static gboolean
check_constraints(
	LfModSetting  *self,
	GVariant      *value,
	GError       **error
){
	gdouble number;

	switch (self->kind) {
	case LF_MOD_SETTING_KIND_INT:
	case LF_MOD_SETTING_KIND_FLOAT:
		number = self->kind == LF_MOD_SETTING_KIND_INT ? (gdouble)g_variant_get_int64(value)
		                                              : g_variant_get_double(value);
		if (number < self->minimum || number > self->maximum) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "setting '%s': %g is outside %g .. %g", self->name, number,
			            self->minimum, self->maximum);
			return FALSE;
		}
		return TRUE;
	case LF_MOD_SETTING_KIND_ENUM:
		if (!g_strv_contains((const gchar * const *)self->choices, g_variant_get_string(value, NULL))) {
			g_autofree gchar *list = NULL;

			list = g_strjoinv(", ", self->choices);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "setting '%s': '%s' is not one of %s", self->name,
			            g_variant_get_string(value, NULL), list);
			return FALSE;
		}
		return TRUE;
	case LF_MOD_SETTING_KIND_BOOL:
	case LF_MOD_SETTING_KIND_STRING:
	default:
		return TRUE;
	}
}

GVariant *
lf_mod_setting_parse_value(
	LfModSetting  *self,
	const gchar   *text,
	GError       **error
){
	g_autoptr(GVariant) value = NULL;
	gboolean flag;
	gdouble number;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(text != NULL, NULL);

	switch (self->kind) {
	case LF_MOD_SETTING_KIND_BOOL:
		if (!parse_boolean(text, &flag)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "setting '%s': '%s' is not true or false", self->name, text);
			return NULL;
		}
		value = g_variant_ref_sink(g_variant_new_boolean(flag));
		break;
	case LF_MOD_SETTING_KIND_INT:
		if (!parse_number(text, &number) || number != floor(number) ||
		    fabs(number) > 9007199254740992.0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "setting '%s': '%s' is not a whole number", self->name, text);
			return NULL;
		}
		value = g_variant_ref_sink(g_variant_new_int64((gint64)number));
		break;
	case LF_MOD_SETTING_KIND_FLOAT:
		if (!parse_number(text, &number)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "setting '%s': '%s' is not a number", self->name, text);
			return NULL;
		}
		value = g_variant_ref_sink(g_variant_new_double(number));
		break;
	case LF_MOD_SETTING_KIND_STRING:
	case LF_MOD_SETTING_KIND_ENUM:
	default:
		value = g_variant_ref_sink(g_variant_new_string(text));
		break;
	}
	if (!check_constraints(self, value, error))
		return NULL;
	return (GVariant *)g_steal_pointer(&value);
}

GVariant *
lf_mod_setting_check_value(
	LfModSetting  *self,
	GVariant      *value,
	GError       **error
){
	g_autoptr(GVariant) converted = NULL;
	gdouble number;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(value != NULL, NULL);

	/* text is parsed as the window or the file would give it */
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING) &&
	    self->kind != LF_MOD_SETTING_KIND_STRING && self->kind != LF_MOD_SETTING_KIND_ENUM)
		return lf_mod_setting_parse_value(self, g_variant_get_string(value, NULL), error);

	/* numbers of any width */
	number = NAN;
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		number = (gdouble)g_variant_get_int64(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT32))
		number = (gdouble)g_variant_get_int32(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
		number = g_variant_get_double(value);

	switch (self->kind) {
	case LF_MOD_SETTING_KIND_BOOL:
		if (g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN))
			converted = g_variant_ref(value);
		break;
	case LF_MOD_SETTING_KIND_INT:
		if (isfinite(number) && number == floor(number))
			converted = g_variant_ref_sink(g_variant_new_int64((gint64)number));
		break;
	case LF_MOD_SETTING_KIND_FLOAT:
		if (isfinite(number))
			converted = g_variant_ref_sink(g_variant_new_double(number));
		break;
	case LF_MOD_SETTING_KIND_STRING:
	case LF_MOD_SETTING_KIND_ENUM:
	default:
		if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
			converted = g_variant_ref(value);
		break;
	}
	if (converted == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "setting '%s': a %s value cannot be a %s setting", self->name,
		            g_variant_get_type_string(value),
		            lf_enum_to_nick(LF_TYPE_MOD_SETTING_KIND, (gint)self->kind));
		return NULL;
	}
	if (!check_constraints(self, converted, error))
		return NULL;
	return (GVariant *)g_steal_pointer(&converted);
}

gchar *
lf_mod_setting_format_value(
	LfModSetting *self,
	GVariant     *value
){
	gchar buffer[G_ASCII_DTOSTR_BUF_SIZE];

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(value != NULL, NULL);

	if (g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN))
		return g_strdup(g_variant_get_boolean(value) ? "true" : "false");
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		return g_strdup_printf("%" G_GINT64_FORMAT, g_variant_get_int64(value));
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
		return g_strdup(g_ascii_formatd(buffer, sizeof(buffer), "%.6g", g_variant_get_double(value)));
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
		return g_strdup(g_variant_get_string(value, NULL));
	return g_variant_print(value, FALSE);
}

/* =========================================================================
 * Schema parsing
 * ========================================================================= */

/* a scalar member of a manifest mapping as text, NULL when absent */
static const gchar *
entry_text(
	GVariant    *entry,
	const gchar *key,
	gboolean    *out_present,
	gboolean    *out_scalar
){
	g_autoptr(GVariant) member = NULL;
	const gchar *text;

	*out_present = FALSE;
	*out_scalar = FALSE;
	member = g_variant_lookup_value(entry, key, NULL);
	if (member == NULL)
		return NULL;
	*out_present = TRUE;
	if (g_variant_is_of_type(member, G_VARIANT_TYPE_VARIANT)) {
		g_autoptr(GVariant) inner = NULL;

		inner = g_variant_get_variant(member);
		g_clear_pointer(&member, g_variant_unref);
		member = g_steal_pointer(&inner);
	}
	if (!g_variant_is_of_type(member, G_VARIANT_TYPE_STRING))
		return NULL;
	*out_scalar = TRUE;
	/* the string lives in the entry, which the caller holds */
	text = g_variant_get_string(member, NULL);
	return g_intern_string(text);
}

/* "[a-z0-9_-]+" */
static gboolean
valid_name(const gchar *name)
{
	const gchar *p;

	if (name == NULL || *name == '\0' || strlen(name) > 64)
		return FALSE;
	for (p = name; *p != '\0'; p++) {
		if (!g_ascii_islower(*p) && !g_ascii_isdigit(*p) && *p != '_' && *p != '-')
			return FALSE;
	}
	return TRUE;
}

/* the `choices` sequence of an enum entry */
static gchar **
entry_choices(
	GVariant     *entry,
	const gchar  *name,
	GError      **error
){
	g_autoptr(GVariant) member = NULL;
	GPtrArray *choices;
	GVariantIter iter;
	GVariant *child;

	member = g_variant_lookup_value(entry, "choices", NULL);
	if (member != NULL && g_variant_is_of_type(member, G_VARIANT_TYPE_VARIANT)) {
		g_autoptr(GVariant) inner = NULL;

		inner = g_variant_get_variant(member);
		g_clear_pointer(&member, g_variant_unref);
		member = g_steal_pointer(&inner);
	}
	if (member == NULL || !g_variant_is_of_type(member, G_VARIANT_TYPE("av")) ||
	    g_variant_n_children(member) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "setting '%s': an enum needs a non-empty 'choices' list", name);
		return NULL;
	}
	choices = g_ptr_array_new_with_free_func(g_free);
	g_variant_iter_init(&iter, member);
	while ((child = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) boxed = child;
		g_autoptr(GVariant) value = NULL;

		value = g_variant_get_variant(boxed);
		if (!g_variant_is_of_type(value, G_VARIANT_TYPE_STRING) ||
		    *g_variant_get_string(value, NULL) == '\0') {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "setting '%s': every choice must be a non-empty word", name);
			g_ptr_array_unref(choices);
			return NULL;
		}
		if (g_ptr_array_find_with_equal_func(choices, g_variant_get_string(value, NULL),
		                                      g_str_equal, NULL)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "setting '%s': choice '%s' is listed twice", name,
			            g_variant_get_string(value, NULL));
			g_ptr_array_unref(choices);
			return NULL;
		}
		g_ptr_array_add(choices, g_variant_dup_string(value, NULL));
	}
	g_ptr_array_add(choices, NULL);
	return (gchar **)g_ptr_array_free(choices, FALSE);
}

/* one schema entry */
static LfModSetting *
parse_entry(
	GVariant     *entry,
	guint         index,
	GError      **error
){
	static const gchar *const known[] = { "name", "type", "default", "min", "max", "label",
	                                      "description", "choices", NULL };
	g_autoptr(LfModSetting) setting = NULL;
	g_autoptr(GVariant) value = NULL;
	g_autoptr(GError) local = NULL;
	GVariantIter iter;
	const gchar *key;
	const gchar *name;
	const gchar *type;
	const gchar *text;
	gboolean present;
	gboolean scalar;
	gint kind;

	if (!g_variant_is_of_type(entry, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "settings entry %u is not a mapping", index + 1);
		return NULL;
	}

	/* --- unknown keys are typos --- */
	g_variant_iter_init(&iter, entry);
	while (g_variant_iter_next(&iter, "{&sv}", &key, NULL)) {
		if (!g_strv_contains(known, key)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "settings entry %u: unknown key '%s'", index + 1, key);
			return NULL;
		}
	}

	/* --- name and type --- */
	name = entry_text(entry, "name", &present, &scalar);
	if (!valid_name(name)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "settings entry %u: 'name' must be a word of a-z, 0-9, '_' and '-'", index + 1);
		return NULL;
	}
	type = entry_text(entry, "type", &present, &scalar);
	if (type == NULL || !lf_enum_from_nick(LF_TYPE_MOD_SETTING_KIND, type, &kind)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "setting '%s': 'type' must be bool, int, float, string or enum", name);
		return NULL;
	}

	setting = g_new0(LfModSetting, 1);
	setting->ref_count = 1;
	setting->name = g_strdup(name);
	setting->kind = (LfModSettingKind)kind;
	setting->minimum = -G_MAXDOUBLE;
	setting->maximum = G_MAXDOUBLE;

	text = entry_text(entry, "label", &present, &scalar);
	setting->label = g_strdup(text != NULL ? text : name);
	text = entry_text(entry, "description", &present, &scalar);
	setting->description = g_strdup(text);

	/* --- range (numbers only) --- */
	text = entry_text(entry, "min", &present, &scalar);
	if (present) {
		if (kind != LF_MOD_SETTING_KIND_INT && kind != LF_MOD_SETTING_KIND_FLOAT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "setting '%s': only int and float settings have a 'min'", name);
			return NULL;
		}
		if (!parse_number(text, &setting->minimum)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "setting '%s': 'min' is not a number", name);
			return NULL;
		}
		setting->has_range = TRUE;
	}
	text = entry_text(entry, "max", &present, &scalar);
	if (present) {
		if (kind != LF_MOD_SETTING_KIND_INT && kind != LF_MOD_SETTING_KIND_FLOAT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "setting '%s': only int and float settings have a 'max'", name);
			return NULL;
		}
		if (!parse_number(text, &setting->maximum)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "setting '%s': 'max' is not a number", name);
			return NULL;
		}
		setting->has_range = TRUE;
	}
	if (setting->minimum > setting->maximum) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "setting '%s': 'min' is above 'max'", name);
		return NULL;
	}

	/* --- choices (enums only) --- */
	if (kind == LF_MOD_SETTING_KIND_ENUM) {
		setting->choices = entry_choices(entry, name, error);
		if (setting->choices == NULL)
			return NULL;
	} else if (g_variant_lookup(entry, "choices", "*", NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "setting '%s': only enum settings have 'choices'", name);
		return NULL;
	}

	/* --- the default: given, or the kind's natural one --- */
	text = entry_text(entry, "default", &present, &scalar);
	if (present && !scalar) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "setting '%s': 'default' must be a single value", name);
		return NULL;
	}
	if (text == NULL) {
		switch (setting->kind) {
		case LF_MOD_SETTING_KIND_BOOL:
			text = "false";
			break;
		case LF_MOD_SETTING_KIND_INT:
		case LF_MOD_SETTING_KIND_FLOAT:
			text = setting->minimum > 0.0 ? NULL : "0";
			break;
		case LF_MOD_SETTING_KIND_ENUM:
			text = setting->choices[0];
			break;
		case LF_MOD_SETTING_KIND_STRING:
		default:
			text = "";
			break;
		}
	}
	if (text == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "setting '%s': a 'default' is needed (0 is below 'min')", name);
		return NULL;
	}
	value = lf_mod_setting_parse_value(setting, text, &local);
	if (value == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "default of %s", local->message);
		return NULL;
	}
	setting->default_value = g_steal_pointer(&value);
	return (LfModSetting *)g_steal_pointer(&setting);
}

GPtrArray *
lf_mod_settings_parse_schema(
	GVariant  *schema,
	GError   **error
){
	g_autoptr(GPtrArray) settings = NULL;
	g_autoptr(GVariant) list = NULL;
	GVariantIter iter;
	GVariant *child;
	guint index;

	g_return_val_if_fail(schema != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	list = g_variant_ref(schema);
	if (g_variant_is_of_type(list, G_VARIANT_TYPE_VARIANT)) {
		GVariant *inner;

		inner = g_variant_get_variant(list);
		g_variant_unref(list);
		list = inner;
	}
	if (!g_variant_is_of_type(list, G_VARIANT_TYPE("av"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "'settings' must be a list of settings");
		return NULL;
	}

	settings = g_ptr_array_new_with_free_func((GDestroyNotify)lf_mod_setting_unref);
	index = 0;
	g_variant_iter_init(&iter, list);
	while ((child = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) boxed = child;
		g_autoptr(GVariant) entry = NULL;
		LfModSetting *setting;
		guint i;

		entry = g_variant_get_variant(boxed);
		setting = parse_entry(entry, index, error);
		if (setting == NULL)
			return NULL;
		for (i = 0; i < settings->len; i++) {
			if (g_strcmp0(((LfModSetting *)g_ptr_array_index(settings, i))->name, setting->name) == 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "setting '%s' is declared twice", setting->name);
				lf_mod_setting_unref(setting);
				return NULL;
			}
		}
		g_ptr_array_add(settings, setting);
		index++;
	}
	return (GPtrArray *)g_steal_pointer(&settings);
}

/* a name of a setting not declared in mod.yaml (a .dfmod's "Section.Key"):
 * any printable text up to 128 bytes */
static gboolean
valid_loose_name(const gchar *name)
{
	const gchar *p;

	if (name == NULL || *name == '\0' || strlen(name) > 128 || !g_utf8_validate(name, -1, NULL))
		return FALSE;
	for (p = name; *p != '\0'; p++) {
		if ((guchar)*p < 0x20 || *p == 0x7f)
			return FALSE;
	}
	return TRUE;
}

LfModSetting *
lf_mod_setting_new(
	const gchar         *name,
	LfModSettingKind     kind,
	const gchar         *label,
	const gchar         *description,
	GVariant            *default_value,
	gdouble              minimum,
	gdouble              maximum,
	const gchar * const *choices,
	GError             **error
){
	g_autoptr(LfModSetting) setting = NULL;
	g_autoptr(GVariant) value = NULL;
	g_autoptr(GError) local = NULL;
	g_autoptr(GVariant) owned = NULL;

	g_return_val_if_fail(default_value != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	/* a floating default is consumed on every path, the refusals included */
	owned = g_variant_ref_sink(default_value);

	/* --- the name, the kind and the range --- */
	if (!valid_loose_name(name)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "a setting name must be 1 .. 128 bytes of printable text");
		return NULL;
	}
	if ((gint)kind < (gint)LF_MOD_SETTING_KIND_BOOL || (gint)kind > (gint)LF_MOD_SETTING_KIND_ENUM) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "setting '%s': unknown type %d", name,
		            (gint)kind);
		return NULL;
	}
	if (isnan(minimum) || isnan(maximum) || minimum > maximum) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "setting '%s': 'min' is above 'max'", name);
		return NULL;
	}
	if (kind == LF_MOD_SETTING_KIND_ENUM && (choices == NULL || choices[0] == NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "setting '%s': an enum needs choices", name);
		return NULL;
	}

	setting = g_new0(LfModSetting, 1);
	setting->ref_count = 1;
	setting->name = g_strdup(name);
	setting->kind = kind;
	setting->label = g_strdup(label != NULL ? label : name);
	setting->description = g_strdup(description);
	setting->minimum = -G_MAXDOUBLE;
	setting->maximum = G_MAXDOUBLE;
	if (kind == LF_MOD_SETTING_KIND_INT || kind == LF_MOD_SETTING_KIND_FLOAT) {
		setting->minimum = minimum;
		setting->maximum = maximum;
		setting->has_range = minimum > -G_MAXDOUBLE || maximum < G_MAXDOUBLE;
	}
	if (kind == LF_MOD_SETTING_KIND_ENUM)
		setting->choices = g_strdupv((gchar **)choices);

	/* --- the default must fit like any value --- */
	value = lf_mod_setting_check_value(setting, default_value, &local);
	if (value == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "default of %s", local->message);
		return NULL;
	}
	setting->default_value = g_steal_pointer(&value);
	return (LfModSetting *)g_steal_pointer(&setting);
}

/* =========================================================================
 * LfModSettings
 * ========================================================================= */

/* one mod with a schema */
typedef struct {
	GPtrArray  *schema;  /* LfModSetting* (owned) */
	GHashTable *values;  /* name -> GVariant (owned) */
} ModEntry;

struct _LfModSettings {
	GObject     parent_instance;

	GHashTable *mods;     /* mod id -> ModEntry */
	GHashTable *pending;  /* mod id -> (name -> text): values without a schema */
	GHashTable *titles;   /* mod id -> title shown by the settings window */
	LfHookBus  *hooks;    /* owned, nullable */
	gchar      *path;     /* nullable */
};

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfModSettings, lf_mod_settings, G_TYPE_OBJECT)

static void
mod_entry_free(gpointer data)
{
	ModEntry *entry;

	entry = (ModEntry *)data;
	g_ptr_array_unref(entry->schema);
	g_hash_table_unref(entry->values);
	g_free(entry);
}

static GHashTable *
new_text_table(void)
{
	return g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
}

static void
lf_mod_settings_finalize(GObject *object)
{
	LfModSettings *self;

	self = LF_MOD_SETTINGS(object);
	g_hash_table_unref(self->mods);
	g_hash_table_unref(self->pending);
	g_hash_table_unref(self->titles);
	g_clear_object(&self->hooks);
	g_free(self->path);
	G_OBJECT_CLASS(lf_mod_settings_parent_class)->finalize(object);
}

static void
lf_mod_settings_class_init(LfModSettingsClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_mod_settings_finalize;

	/**
	 * LfModSettings::changed:
	 * @settings: the store
	 * @mod_id: the mod
	 * @name: the setting
	 *
	 * A setting took another value (set, reset or a file load).
	 */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_STRING);
}

static void
lf_mod_settings_init(LfModSettings *self)
{
	self->mods = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, mod_entry_free);
	self->pending = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                      (GDestroyNotify)g_hash_table_unref);
	self->titles = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
}

LfModSettings *
lf_mod_settings_new(void)
{
	return (LfModSettings *)g_object_new(LF_TYPE_MOD_SETTINGS, NULL);
}

/* the setting @name of @entry, NULL when absent */
static LfModSetting *
entry_find(
	ModEntry    *entry,
	const gchar *name
){
	guint i;

	for (i = 0; i < entry->schema->len; i++) {
		LfModSetting *setting;

		setting = (LfModSetting *)g_ptr_array_index(entry->schema, i);
		if (g_strcmp0(setting->name, name) == 0)
			return setting;
	}
	return NULL;
}

/* "changed" and the hook */
static void
notify_changed(
	LfModSettings *self,
	const gchar   *mod_id,
	LfModSetting  *setting,
	GVariant      *value
){
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0, mod_id, setting->name);
	if (self->hooks != NULL &&
	    lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_MOD_SETTING_CHANGED) > 0) {
		g_autoptr(LfHookEvent) event = NULL;
		g_autofree gchar *text = NULL;

		text = lf_mod_setting_format_value(setting, value);
		event = lf_hook_event_new(LF_HOOK_MOD_SETTING_CHANGED);
		lf_hook_event_set_string(event, "mod", mod_id);
		lf_hook_event_set_string(event, "name", setting->name);
		lf_hook_event_set_string(event, "value", text);
		lf_hook_event_set_string(event, "type", lf_enum_to_nick(LF_TYPE_MOD_SETTING_KIND,
		                                                         (gint)setting->kind));
		lf_hook_bus_emit(self->hooks, event);
	}
}

/* writes the file after a change; a failure is reported, not fatal */
static void
autosave(LfModSettings *self)
{
	g_autoptr(GError) error = NULL;

	if (self->path != NULL && !lf_mod_settings_save(self, &error))
		g_warning("mod settings: %s", error->message);
}

void
lf_mod_settings_register_mod(
	LfModSettings *self,
	const gchar   *mod_id,
	GPtrArray     *schema
){
	ModEntry *entry;
	GHashTable *stored;
	guint i;

	g_return_if_fail(LF_IS_MOD_SETTINGS(self));
	g_return_if_fail(mod_id != NULL);
	g_return_if_fail(schema != NULL);

	entry = g_new0(ModEntry, 1);
	entry->schema = g_ptr_array_new_with_free_func((GDestroyNotify)lf_mod_setting_unref);
	entry->values = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                      (GDestroyNotify)g_variant_unref);
	stored = (GHashTable *)g_hash_table_lookup(self->pending, mod_id);

	for (i = 0; i < schema->len; i++) {
		LfModSetting *setting;
		GVariant *value;
		const gchar *text;

		setting = (LfModSetting *)g_ptr_array_index(schema, i);
		g_ptr_array_add(entry->schema, lf_mod_setting_ref(setting));

		/* the player's value when it still fits, else the default */
		value = NULL;
		text = stored != NULL ? (const gchar *)g_hash_table_lookup(stored, setting->name) : NULL;
		if (text != NULL) {
			g_autoptr(GError) error = NULL;

			value = lf_mod_setting_parse_value(setting, text, &error);
			if (value == NULL)
				g_message("mod settings: %s: stored %s; using the default", mod_id, error->message);
		}
		if (value == NULL)
			value = g_variant_ref(setting->default_value);
		g_hash_table_insert(entry->values, g_strdup(setting->name), value);
	}
	g_hash_table_replace(self->mods, g_strdup(mod_id), entry);
	g_hash_table_remove(self->pending, mod_id);
}

gboolean
lf_mod_settings_register_from_manifest(
	LfModSettings  *self,
	const gchar    *mod_id,
	GVariant       *extra,
	GError        **error
){
	g_autoptr(GVariant) schema_value = NULL;
	g_autoptr(GPtrArray) schema = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LF_IS_MOD_SETTINGS(self), FALSE);
	g_return_val_if_fail(mod_id != NULL, FALSE);

	if (extra == NULL || !g_variant_is_of_type(extra, G_VARIANT_TYPE_VARDICT))
		return TRUE;
	schema_value = g_variant_lookup_value(extra, "settings", NULL);
	if (schema_value == NULL)
		return TRUE;
	schema = lf_mod_settings_parse_schema(schema_value, &local);
	if (schema == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "mod %s: %s", mod_id, local->message);
		return FALSE;
	}
	lf_mod_settings_register_mod(self, mod_id, schema);
	return TRUE;
}

/* keeps @entry's values as text for a later registration */
static void
keep_pending(
	LfModSettings *self,
	const gchar   *mod_id,
	ModEntry      *entry
){
	GHashTable *stored;
	guint i;

	stored = new_text_table();
	for (i = 0; i < entry->schema->len; i++) {
		LfModSetting *setting;
		GVariant *value;

		setting = (LfModSetting *)g_ptr_array_index(entry->schema, i);
		value = (GVariant *)g_hash_table_lookup(entry->values, setting->name);
		if (value != NULL && !g_variant_equal(value, setting->default_value))
			g_hash_table_insert(stored, g_strdup(setting->name),
			                    lf_mod_setting_format_value(setting, value));
	}
	if (g_hash_table_size(stored) > 0)
		g_hash_table_replace(self->pending, g_strdup(mod_id), stored);
	else
		g_hash_table_unref(stored);
}

void
lf_mod_settings_unregister_mod(
	LfModSettings *self,
	const gchar   *mod_id
){
	ModEntry *entry;

	g_return_if_fail(LF_IS_MOD_SETTINGS(self));
	g_return_if_fail(mod_id != NULL);

	entry = (ModEntry *)g_hash_table_lookup(self->mods, mod_id);
	if (entry == NULL)
		return;
	keep_pending(self, mod_id, entry);
	g_hash_table_remove(self->mods, mod_id);
}

gboolean
lf_mod_settings_has_mod(
	LfModSettings *self,
	const gchar   *mod_id
){
	g_return_val_if_fail(LF_IS_MOD_SETTINGS(self), FALSE);
	return mod_id != NULL && g_hash_table_contains(self->mods, mod_id);
}

static gint
compare_strings(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

gchar **
lf_mod_settings_list_mods(LfModSettings *self)
{
	GPtrArray *ids;
	GHashTableIter iter;
	gpointer key;

	g_return_val_if_fail(LF_IS_MOD_SETTINGS(self), NULL);

	ids = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->mods);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(ids, g_strdup((const gchar *)key));
	g_ptr_array_sort(ids, compare_strings);
	g_ptr_array_add(ids, NULL);
	return (gchar **)g_ptr_array_free(ids, FALSE);
}

GPtrArray *
lf_mod_settings_get_schema(
	LfModSettings *self,
	const gchar   *mod_id
){
	ModEntry *entry;

	g_return_val_if_fail(LF_IS_MOD_SETTINGS(self), NULL);

	entry = mod_id != NULL ? (ModEntry *)g_hash_table_lookup(self->mods, mod_id) : NULL;
	return entry != NULL ? entry->schema : NULL;
}

LfModSetting *
lf_mod_settings_find(
	LfModSettings *self,
	const gchar   *mod_id,
	const gchar   *name
){
	ModEntry *entry;

	g_return_val_if_fail(LF_IS_MOD_SETTINGS(self), NULL);

	entry = mod_id != NULL ? (ModEntry *)g_hash_table_lookup(self->mods, mod_id) : NULL;
	return entry != NULL && name != NULL ? entry_find(entry, name) : NULL;
}

GVariant *
lf_mod_settings_get_value(
	LfModSettings *self,
	const gchar   *mod_id,
	const gchar   *name
){
	ModEntry *entry;

	g_return_val_if_fail(LF_IS_MOD_SETTINGS(self), NULL);

	entry = mod_id != NULL ? (ModEntry *)g_hash_table_lookup(self->mods, mod_id) : NULL;
	if (entry == NULL || name == NULL)
		return NULL;
	return (GVariant *)g_hash_table_lookup(entry->values, name);
}

gboolean
lf_mod_settings_get_boolean(
	LfModSettings *self,
	const gchar   *mod_id,
	const gchar   *name,
	gboolean       fallback
){
	GVariant *value;

	value = lf_mod_settings_get_value(self, mod_id, name);
	if (value == NULL || !g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN))
		return fallback;
	return g_variant_get_boolean(value);
}

gint64
lf_mod_settings_get_int(
	LfModSettings *self,
	const gchar   *mod_id,
	const gchar   *name,
	gint64         fallback
){
	GVariant *value;

	value = lf_mod_settings_get_value(self, mod_id, name);
	if (value != NULL && g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		return g_variant_get_int64(value);
	if (value != NULL && g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
		return (gint64)g_variant_get_double(value);
	return fallback;
}

gdouble
lf_mod_settings_get_double(
	LfModSettings *self,
	const gchar   *mod_id,
	const gchar   *name,
	gdouble        fallback
){
	GVariant *value;

	value = lf_mod_settings_get_value(self, mod_id, name);
	if (value != NULL && g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
		return g_variant_get_double(value);
	if (value != NULL && g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		return (gdouble)g_variant_get_int64(value);
	return fallback;
}

gchar *
lf_mod_settings_get_text(
	LfModSettings *self,
	const gchar   *mod_id,
	const gchar   *name
){
	LfModSetting *setting;
	GVariant *value;

	setting = lf_mod_settings_find(self, mod_id, name);
	value = lf_mod_settings_get_value(self, mod_id, name);
	if (setting == NULL || value == NULL)
		return NULL;
	return lf_mod_setting_format_value(setting, value);
}

void
lf_mod_settings_set_title(
	LfModSettings *self,
	const gchar   *mod_id,
	const gchar   *title
){
	g_return_if_fail(LF_IS_MOD_SETTINGS(self));
	g_return_if_fail(mod_id != NULL);

	if (title == NULL)
		g_hash_table_remove(self->titles, mod_id);
	else
		g_hash_table_replace(self->titles, g_strdup(mod_id), g_strdup(title));
}

const gchar *
lf_mod_settings_get_title(
	LfModSettings *self,
	const gchar   *mod_id
){
	g_return_val_if_fail(LF_IS_MOD_SETTINGS(self), NULL);
	g_return_val_if_fail(mod_id != NULL, NULL);

	return (const gchar *)g_hash_table_lookup(self->titles, mod_id);
}

/* stores an already checked value; notifies when it changed */
static void
store_value(
	LfModSettings *self,
	const gchar   *mod_id,
	ModEntry      *entry,
	LfModSetting  *setting,
	GVariant      *value
){
	GVariant *old;

	old = (GVariant *)g_hash_table_lookup(entry->values, setting->name);
	if (old != NULL && g_variant_equal(old, value))
		return;
	g_hash_table_insert(entry->values, g_strdup(setting->name), g_variant_ref(value));
	notify_changed(self, mod_id, setting, value);
}

gboolean
lf_mod_settings_set_value(
	LfModSettings  *self,
	const gchar    *mod_id,
	const gchar    *name,
	GVariant       *value,
	GError        **error
){
	g_autoptr(GVariant) checked = NULL;
	ModEntry *entry;
	LfModSetting *setting;

	g_return_val_if_fail(LF_IS_MOD_SETTINGS(self), FALSE);
	g_return_val_if_fail(mod_id != NULL, FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(value != NULL, FALSE);

	g_variant_ref_sink(value);
	entry = (ModEntry *)g_hash_table_lookup(self->mods, mod_id);
	setting = entry != NULL ? entry_find(entry, name) : NULL;
	if (setting == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "mod %s has no setting '%s'", mod_id, name);
		g_variant_unref(value);
		return FALSE;
	}
	checked = lf_mod_setting_check_value(setting, value, error);
	g_variant_unref(value);
	if (checked == NULL)
		return FALSE;
	store_value(self, mod_id, entry, setting, checked);
	autosave(self);
	return TRUE;
}

gboolean
lf_mod_settings_set_text(
	LfModSettings  *self,
	const gchar    *mod_id,
	const gchar    *name,
	const gchar    *text,
	GError        **error
){
	g_autoptr(GVariant) value = NULL;
	LfModSetting *setting;

	g_return_val_if_fail(LF_IS_MOD_SETTINGS(self), FALSE);
	g_return_val_if_fail(text != NULL, FALSE);

	setting = lf_mod_settings_find(self, mod_id, name);
	if (setting == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "mod %s has no setting '%s'", mod_id != NULL ? mod_id : "(none)",
		            name != NULL ? name : "(none)");
		return FALSE;
	}
	value = lf_mod_setting_parse_value(setting, text, error);
	if (value == NULL)
		return FALSE;
	return lf_mod_settings_set_value(self, mod_id, name, value, error);
}

void
lf_mod_settings_reset(
	LfModSettings *self,
	const gchar   *mod_id,
	const gchar   *name
){
	ModEntry *entry;
	guint i;

	g_return_if_fail(LF_IS_MOD_SETTINGS(self));
	g_return_if_fail(mod_id != NULL);

	entry = (ModEntry *)g_hash_table_lookup(self->mods, mod_id);
	if (entry == NULL)
		return;
	for (i = 0; i < entry->schema->len; i++) {
		LfModSetting *setting;

		setting = (LfModSetting *)g_ptr_array_index(entry->schema, i);
		if (name == NULL || g_strcmp0(setting->name, name) == 0)
			store_value(self, mod_id, entry, setting, setting->default_value);
	}
	autosave(self);
}

void
lf_mod_settings_set_hooks(
	LfModSettings *self,
	LfHookBus     *hooks
){
	g_return_if_fail(LF_IS_MOD_SETTINGS(self));
	g_return_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks));

	g_set_object(&self->hooks, hooks);
}

void
lf_mod_settings_set_path(
	LfModSettings *self,
	const gchar   *path
){
	g_return_if_fail(LF_IS_MOD_SETTINGS(self));

	g_free(self->path);
	self->path = g_strdup(path);
}

const gchar *
lf_mod_settings_get_path(LfModSettings *self)
{
	g_return_val_if_fail(LF_IS_MOD_SETTINGS(self), NULL);
	return self->path;
}

gchar *
lf_mod_settings_get_default_path(void)
{
	g_autofree gchar *dir = NULL;

	dir = lf_fs_get_account_config_dir();
	return g_build_filename(dir, LF_MOD_SETTINGS_FILE_NAME, NULL);
}

/* =========================================================================
 * The file
 * ========================================================================= */

/* the scalar text of a YAML node, NULL for anything else */
static const gchar *
node_text(YamlNode *node)
{
	if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_SCALAR)
		return NULL;
	return yaml_node_get_string(node);
}

gboolean
lf_mod_settings_load(
	LfModSettings  *self,
	GError        **error
){
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GError) local = NULL;
	g_autoptr(GHashTable) staged = NULL;
	g_autofree gchar *text = NULL;
	YamlNode *root_node;
	YamlMapping *root;
	YamlNode *mods_node;
	YamlMapping *mods;
	GHashTableIter iter;
	gpointer key;
	gpointer data;
	gsize length;
	guint i;

	g_return_val_if_fail(LF_IS_MOD_SETTINGS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->path == NULL || !g_file_test(self->path, G_FILE_TEST_EXISTS))
		return TRUE;
	if (!g_file_get_contents(self->path, &text, &length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", self->path, local->message);
		return FALSE;
	}

	/* --- parse and stage: mod id -> (name -> text) --- */
	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, text, (gssize)length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", self->path, local->message);
		return FALSE;
	}
	staged = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_hash_table_unref);
	root_node = yaml_parser_get_root(parser);
	if (root_node != NULL && yaml_node_get_node_type(root_node) != YAML_NODE_NULL) {
		if (yaml_node_get_node_type(root_node) != YAML_NODE_MAPPING) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: expected a mapping", self->path);
			return FALSE;
		}
		root = yaml_node_get_mapping(root_node);
		if (yaml_mapping_has_member(root, "version") &&
		    yaml_mapping_get_int_member(root, "version") > LF_MOD_SETTINGS_FILE_VERSION) {
			g_set_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE,
			            "%s: version %" G_GINT64_FORMAT " is newer than this build reads (%d)",
			            self->path, yaml_mapping_get_int_member(root, "version"),
			            LF_MOD_SETTINGS_FILE_VERSION);
			return FALSE;
		}
		mods_node = yaml_mapping_get_member(root, "mods");
		if (mods_node != NULL && yaml_node_get_node_type(mods_node) != YAML_NODE_NULL) {
			if (yaml_node_get_node_type(mods_node) != YAML_NODE_MAPPING) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: 'mods' is not a mapping",
				            self->path);
				return FALSE;
			}
			mods = yaml_node_get_mapping(mods_node);
			for (i = 0; i < yaml_mapping_get_size(mods); i++) {
				YamlNode *values_node;
				YamlMapping *values;
				GHashTable *texts;
				guint j;

				values_node = yaml_mapping_get_value(mods, i);
				if (values_node == NULL || yaml_node_get_node_type(values_node) != YAML_NODE_MAPPING) {
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
					            "%s: the settings of %s are not a mapping", self->path,
					            yaml_mapping_get_key(mods, i));
					return FALSE;
				}
				values = yaml_node_get_mapping(values_node);
				texts = new_text_table();
				for (j = 0; j < yaml_mapping_get_size(values); j++) {
					const gchar *value_text;

					value_text = node_text(yaml_mapping_get_value(values, j));
					if (value_text == NULL) {
						g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
						            "%s: %s.%s is not a single value", self->path,
						            yaml_mapping_get_key(mods, i), yaml_mapping_get_key(values, j));
						g_hash_table_unref(texts);
						return FALSE;
					}
					g_hash_table_insert(texts, g_strdup(yaml_mapping_get_key(values, j)),
					                    g_strdup(value_text));
				}
				g_hash_table_replace(staged, g_strdup(yaml_mapping_get_key(mods, i)), texts);
			}
		}
	}

	/* --- apply: registered mods take what fits, the rest waits --- */
	g_hash_table_remove_all(self->pending);
	g_hash_table_iter_init(&iter, self->mods);
	while (g_hash_table_iter_next(&iter, &key, &data)) {
		ModEntry *entry;
		GHashTable *texts;

		entry = (ModEntry *)data;
		texts = (GHashTable *)g_hash_table_lookup(staged, key);
		for (i = 0; i < entry->schema->len; i++) {
			g_autoptr(GVariant) value = NULL;
			LfModSetting *setting;
			const gchar *value_text;

			setting = (LfModSetting *)g_ptr_array_index(entry->schema, i);
			value_text = texts != NULL ? (const gchar *)g_hash_table_lookup(texts, setting->name) : NULL;
			if (value_text != NULL) {
				g_autoptr(GError) bad = NULL;

				value = lf_mod_setting_parse_value(setting, value_text, &bad);
				if (value == NULL)
					g_message("mod settings: %s: stored %s; using the default",
					        (const gchar *)key, bad->message);
			}
			store_value(self, (const gchar *)key, entry, setting,
			            value != NULL ? value : setting->default_value);
		}
		g_hash_table_remove(staged, key);
	}
	g_hash_table_iter_init(&iter, staged);
	while (g_hash_table_iter_next(&iter, &key, &data)) {
		g_hash_table_iter_steal(&iter);
		g_hash_table_replace(self->pending, key, data);
	}
	return TRUE;
}

/* the values of one mod that differ from their defaults */
static YamlMapping *
mod_values(ModEntry *entry)
{
	YamlMapping *values;
	guint i;

	values = yaml_mapping_new();
	for (i = 0; i < entry->schema->len; i++) {
		g_autofree gchar *text = NULL;
		LfModSetting *setting;
		GVariant *value;

		setting = (LfModSetting *)g_ptr_array_index(entry->schema, i);
		value = (GVariant *)g_hash_table_lookup(entry->values, setting->name);
		if (value == NULL || g_variant_equal(value, setting->default_value))
			continue;
		text = lf_mod_setting_format_value(setting, value);
		yaml_mapping_set_string_member(values, setting->name, text);
	}
	return values;
}

gboolean
lf_mod_settings_save(
	LfModSettings  *self,
	GError        **error
){
	g_autoptr(YamlMapping) root = NULL;
	g_autoptr(YamlMapping) mods = NULL;
	g_autoptr(YamlNode) root_node = NULL;
	g_autoptr(YamlGenerator) generator = NULL;
	g_autoptr(GPtrArray) ids = NULL;
	g_autofree gchar *data = NULL;
	g_autofree gchar *dir = NULL;
	GHashTableIter iter;
	gpointer key;
	gsize length;
	guint i;

	g_return_val_if_fail(LF_IS_MOD_SETTINGS(self), FALSE);

	if (self->path == NULL)
		return TRUE;

	/* --- every mod with a value, sorted, so the file diffs well --- */
	ids = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->mods);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(ids, key);
	g_hash_table_iter_init(&iter, self->pending);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		if (!g_hash_table_contains(self->mods, key))
			g_ptr_array_add(ids, key);
	}
	g_ptr_array_sort(ids, compare_strings);

	mods = yaml_mapping_new();
	for (i = 0; i < ids->len; i++) {
		g_autoptr(YamlMapping) values = NULL;
		const gchar *id;
		ModEntry *entry;

		id = (const gchar *)g_ptr_array_index(ids, i);
		entry = (ModEntry *)g_hash_table_lookup(self->mods, id);
		if (entry != NULL) {
			values = mod_values(entry);
		} else {
			GHashTableIter text_iter;
			gpointer name;
			gpointer text;

			values = yaml_mapping_new();
			g_hash_table_iter_init(&text_iter, (GHashTable *)g_hash_table_lookup(self->pending, id));
			while (g_hash_table_iter_next(&text_iter, &name, &text))
				yaml_mapping_set_string_member(values, (const gchar *)name, (const gchar *)text);
		}
		if (yaml_mapping_get_size(values) > 0)
			yaml_mapping_set_mapping_member(mods, id, values);
	}

	root = yaml_mapping_new();
	yaml_mapping_set_int_member(root, "version", LF_MOD_SETTINGS_FILE_VERSION);
	yaml_mapping_set_mapping_member(root, "mods", mods);
	root_node = yaml_node_new_mapping(root);

	generator = yaml_generator_new();
	yaml_generator_set_root(generator, root_node);
	data = yaml_generator_to_data(generator, &length, error);
	if (data == NULL)
		return FALSE;
	dir = g_path_get_dirname(self->path);
	if (g_mkdir_with_parents(dir, 0700) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot create %s", dir);
		return FALSE;
	}
	return g_file_set_contents(self->path, data, (gssize)length, error);
}
