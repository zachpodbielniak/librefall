/*
 * lf-dfmod-settings.c - a .dfmod bundle's mod settings, changeable by the player
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The `modsettings` text asset is Daggerfall Unity's ModSettings
 * document (Assets/Game/Addons/ModSupport/ModSettings, MIT): a
 * "Sections" array of { Name, Description, IsAdvanced, Keys }, each key
 * { Name, Description, Value, $type } plus its type's own members (Min
 * and Max of the sliders, Options of a MultipleChoiceKey).  The key
 * types map onto #LfModSettingKind:
 *
 *   ToggleKey            bool
 *   SliderIntKey         int, Min .. Max
 *   SliderFloatKey       float, Min .. Max
 *   MultipleChoiceKey    enum of Options (Daggerfall Unity stores the
 *                        index; lf_dfmod_get_setting_int() gives it)
 *   TextKey              string
 *   ColorKey             string "#RRGGBBAA"
 *   TupleIntKey,
 *   TupleFloatKey        string "first, second"
 *
 * A key without a `$type` (hand-written files) is typed by its value.
 * The per-bundle state hangs off the bundle as qdata; a registry of weak
 * references to the open bundles lets the default store reach every one
 * and lets lf_dfmod_lookup() find a bundle by its settings id.
 */

#include "librefall.h"
#include "mod/lf-dfmod-private.h"

#include <json-glib/json-glib.h>

#include <math.h>
#include <string.h>

#define STATE_KEY      "lf-dfmod-settings"
#define STORE_IDS_KEY  "lf-dfmod-settings-ids"

/* one key of the bundle */
typedef struct {
	LfModSetting *setting;  /* owned */
	gchar        *section;  /* "" when the section has no name */
	gchar        *key;
} Entry;

/* the settings state of one bundle (qdata) */
typedef struct {
	LfDfmod       *owner;      /* borrowed: the state lives inside it */
	gchar         *id;         /* "dfmod:NAME" */
	gboolean       parsed;
	GArray        *entries;    /* Entry */
	GPtrArray     *schema;     /* LfModSetting* (owned), the entries' order */
	LfModSettings *store;      /* owned, nullable */
	gulong         changed_id;
} State;

enum {
	SIGNAL_SETTING_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_LOCK_DEFINE_STATIC(registry);
static GPtrArray *live_bundles;        /* GWeakRef* to the open bundles */
static LfModSettings *default_store;   /* weak */

static void
entry_clear(gpointer data)
{
	Entry *entry;

	entry = (Entry *)data;
	g_clear_pointer(&entry->setting, lf_mod_setting_unref);
	g_clear_pointer(&entry->section, g_free);
	g_clear_pointer(&entry->key, g_free);
}

static void
weak_ref_free(gpointer data)
{
	g_weak_ref_clear((GWeakRef *)data);
	g_free(data);
}

/* ------------------------------------------------------------------ */
/* registration in a store                                            */
/* ------------------------------------------------------------------ */

/* how many bundles of each id a store holds (qdata of the store) */
static GHashTable *
store_ids(LfModSettings *store)
{
	GHashTable *ids;

	ids = (GHashTable *)g_object_get_data(G_OBJECT(store), STORE_IDS_KEY);
	if (ids == NULL) {
		ids = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
		g_object_set_data_full(G_OBJECT(store), STORE_IDS_KEY, ids, (GDestroyNotify)g_hash_table_unref);
	}
	return ids;
}

/* the store's change of one of our settings -> LfDfmod::setting-changed */
static void
on_store_changed(
	LfModSettings *store,
	const gchar   *mod_id,
	const gchar   *name,
	gpointer       user_data
){
	State *state;
	guint i;

	(void)store;
	state = (State *)user_data;
	if (g_strcmp0(mod_id, state->id) != 0)
		return;
	for (i = 0; i < state->entries->len; i++) {
		Entry *entry;

		entry = &g_array_index(state->entries, Entry, i);
		if (g_strcmp0(lf_mod_setting_get_name(entry->setting), name) == 0) {
			g_signal_emit(state->owner, signals[SIGNAL_SETTING_CHANGED], 0, entry->section, entry->key);
			return;
		}
	}
}

/* leaves the store: the last bundle of the id unregisters it (the
 * player's values stay in the store's file) */
static void
detach(State *state)
{
	GHashTable *ids;
	guint count;

	if (state->store == NULL)
		return;
	g_clear_signal_handler(&state->changed_id, state->store);
	ids = store_ids(state->store);
	count = GPOINTER_TO_UINT(g_hash_table_lookup(ids, state->id));
	if (count <= 1) {
		g_hash_table_remove(ids, state->id);
		lf_mod_settings_unregister_mod(state->store, state->id);
		lf_mod_settings_set_title(state->store, state->id, NULL);
	} else {
		g_hash_table_replace(ids, g_strdup(state->id), GUINT_TO_POINTER(count - 1));
	}
	g_clear_object(&state->store);
}

static void
state_free(gpointer data)
{
	State *state;

	state = (State *)data;
	detach(state);
	g_free(state->id);
	g_array_unref(state->entries);
	g_ptr_array_unref(state->schema);
	g_free(state);
}

/* the bundle's state, made the first time */
static State *
state_of(LfDfmod *self)
{
	State *state;

	state = (State *)g_object_get_data(G_OBJECT(self), STATE_KEY);
	if (state != NULL)
		return state;
	state = g_new0(State, 1);
	state->owner = self;
	state->id = g_strconcat(LF_DFMOD_SETTINGS_ID_PREFIX, lf_dfmod_get_name(self), NULL);
	state->entries = g_array_new(FALSE, TRUE, sizeof(Entry));
	g_array_set_clear_func(state->entries, entry_clear);
	state->schema = g_ptr_array_new_with_free_func((GDestroyNotify)lf_mod_setting_unref);
	g_object_set_data_full(G_OBJECT(self), STATE_KEY, state, state_free);
	return state;
}

/* ------------------------------------------------------------------ */
/* the modsettings document                                           */
/* ------------------------------------------------------------------ */

/* a number member, FALSE when missing or no number */
static gboolean
member_number(
	JsonObject  *object,
	const gchar *name,
	gdouble     *out
){
	JsonNode *node;
	GType type;

	node = json_object_get_member(object, name);
	if (node == NULL || !JSON_NODE_HOLDS_VALUE(node))
		return FALSE;
	type = json_node_get_value_type(node);
	if (type != G_TYPE_INT64 && type != G_TYPE_DOUBLE)
		return FALSE;
	*out = json_node_get_double(node);
	return isfinite(*out);
}

/* a string member, NULL when missing or no string */
static const gchar *
member_string(
	JsonObject  *object,
	const gchar *name
){
	JsonNode *node;

	node = json_object_get_member(object, name);
	if (node == NULL || !JSON_NODE_HOLDS_VALUE(node) || json_node_get_value_type(node) != G_TYPE_STRING)
		return NULL;
	return json_node_get_string(node);
}

/* "DaggerfallWorkshop.Game.Utility.ModSupport.ModSettings.SliderIntKey" -> "SliderIntKey" */
static const gchar *
short_type(const gchar *type)
{
	const gchar *dot;

	if (type == NULL)
		return NULL;
	dot = strrchr(type, '.');
	return dot != NULL ? dot + 1 : type;
}

/* a ColorKey's value as "#RRGGBBAA" (an object of r, g, b, a or a hex text) */
static gchar *
color_text(JsonNode *value)
{
	static const gchar *const names[] = { "r", "g", "b", "a" };
	gdouble channel[4];
	JsonObject *object;
	const gchar *text;
	guint i;

	if (JSON_NODE_HOLDS_VALUE(value) && json_node_get_value_type(value) == G_TYPE_STRING) {
		text = json_node_get_string(value);
		if (text[0] == '#')
			text++;
		if (strlen(text) != 6 && strlen(text) != 8)
			return NULL;
		for (i = 0; text[i] != '\0'; i++) {
			if (!g_ascii_isxdigit(text[i]))
				return NULL;
		}
		return strlen(text) == 6 ? g_strdup_printf("#%sFF", text) : g_strdup_printf("#%s", text);
	}
	if (!JSON_NODE_HOLDS_OBJECT(value))
		return NULL;
	object = json_node_get_object(value);
	for (i = 0; i < 4; i++) {
		if (!member_number(object, names[i], &channel[i]))
			return NULL;
		channel[i] = CLAMP(channel[i], 0.0, 255.0);
	}
	return g_strdup_printf("#%02X%02X%02X%02X", (guint)channel[0], (guint)channel[1], (guint)channel[2],
	                       (guint)channel[3]);
}

/* a tuple key's value as "first, second" ({ First, Second } or { Item1, Item2 }) */
static gchar *
tuple_text(
	JsonNode *value,
	gboolean  whole
){
	gchar a[G_ASCII_DTOSTR_BUF_SIZE];
	gchar b[G_ASCII_DTOSTR_BUF_SIZE];
	JsonObject *object;
	gdouble first;
	gdouble second;

	if (!JSON_NODE_HOLDS_OBJECT(value))
		return NULL;
	object = json_node_get_object(value);
	if (!(member_number(object, "First", &first) && member_number(object, "Second", &second)) &&
	    !(member_number(object, "Item1", &first) && member_number(object, "Item2", &second)))
		return NULL;
	if (whole)
		return g_strdup_printf("%" G_GINT64_FORMAT ", %" G_GINT64_FORMAT, (gint64)first, (gint64)second);
	return g_strdup_printf("%s, %s", g_ascii_formatd(a, sizeof(a), "%g", first),
	                       g_ascii_formatd(b, sizeof(b), "%g", second));
}

/*
 * parse_key:
 * One key as a setting named @name, or NULL with @error (the caller logs
 * it).  A slider's value outside its range is clamped (as
 * Daggerfall Unity's slider would show it).
 */
static LfModSetting *
parse_key(
	JsonObject   *object,
	const gchar  *name,
	const gchar  *key,
	GError      **error
){
	g_autoptr(GVariant) value = NULL;
	g_auto(GStrv) choices = NULL;
	g_autofree gchar *label = NULL;
	const gchar *type;
	const gchar *description;
	JsonNode *node;
	GType value_type;
	LfModSettingKind kind;
	gdouble minimum;
	gdouble maximum;
	gdouble number;

	node = json_object_get_member(object, "Value");
	type = short_type(member_string(object, "$type"));
	description = member_string(object, "Description");
	minimum = -G_MAXDOUBLE;
	maximum = G_MAXDOUBLE;
	value_type = node != NULL && JSON_NODE_HOLDS_VALUE(node) ? json_node_get_value_type(node) : G_TYPE_INVALID;

	/* --- a key without a $type is typed by its value --- */
	if (type == NULL) {
		if (value_type == G_TYPE_BOOLEAN)
			type = "ToggleKey";
		else if (value_type == G_TYPE_INT64)
			type = "SliderIntKey";
		else if (value_type == G_TYPE_DOUBLE)
			type = "SliderFloatKey";
		else if (value_type == G_TYPE_STRING)
			type = "TextKey";
		else {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: no $type and no plain value", key);
			return NULL;
		}
	}

	if (strcmp(type, "ToggleKey") == 0) {
		if (value_type != G_TYPE_BOOLEAN) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a ToggleKey's value is no boolean", key);
			return NULL;
		}
		kind = LF_MOD_SETTING_KIND_BOOL;
		value = g_variant_ref_sink(g_variant_new_boolean(json_node_get_boolean(node)));
	} else if (strcmp(type, "SliderIntKey") == 0 || strcmp(type, "SliderFloatKey") == 0) {
		gboolean whole;

		whole = strcmp(type, "SliderIntKey") == 0;
		if (value_type != G_TYPE_INT64 && value_type != G_TYPE_DOUBLE) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a %s's value is no number", key, type);
			return NULL;
		}
		number = json_node_get_double(node);
		(void)member_number(object, "Min", &minimum);
		(void)member_number(object, "Max", &maximum);
		if (minimum > maximum) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: Min %g is above Max %g", key, minimum,
			            maximum);
			return NULL;
		}
		if (number < minimum || number > maximum) {
			g_message("dfmod settings: %s: %g is outside %g .. %g; clamped", key, number, minimum, maximum);
			number = CLAMP(number, minimum, maximum);
		}
		if (whole) {
			kind = LF_MOD_SETTING_KIND_INT;
			minimum = minimum > -G_MAXDOUBLE ? ceil(minimum) : minimum;
			maximum = maximum < G_MAXDOUBLE ? floor(maximum) : maximum;
			value = g_variant_ref_sink(g_variant_new_int64((gint64)CLAMP(round(number), -9.0e15, 9.0e15)));
		} else {
			kind = LF_MOD_SETTING_KIND_FLOAT;
			value = g_variant_ref_sink(g_variant_new_double(number));
		}
	} else if (strcmp(type, "MultipleChoiceKey") == 0) {
		JsonNode *options;
		GPtrArray *list;
		guint i;

		options = json_object_get_member(object, "Options");
		if (options == NULL || !JSON_NODE_HOLDS_ARRAY(options) ||
		    json_array_get_length(json_node_get_array(options)) == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a MultipleChoiceKey without Options", key);
			return NULL;
		}
		list = g_ptr_array_new();
		for (i = 0; i < json_array_get_length(json_node_get_array(options)); i++) {
			JsonNode *option;

			option = json_array_get_element(json_node_get_array(options), i);
			g_ptr_array_add(list, g_strdup(JSON_NODE_HOLDS_VALUE(option) &&
			                               json_node_get_value_type(option) == G_TYPE_STRING
			                               ? json_node_get_string(option) : ""));
		}
		g_ptr_array_add(list, NULL);
		choices = (gchar **)g_ptr_array_free(list, FALSE);
		number = value_type == G_TYPE_INT64 ? json_node_get_double(node) : 0.0;
		number = CLAMP(number, 0.0, (gdouble)(g_strv_length(choices) - 1));
		kind = LF_MOD_SETTING_KIND_ENUM;
		value = g_variant_ref_sink(g_variant_new_string(choices[(guint)number]));
	} else if (strcmp(type, "TextKey") == 0) {
		kind = LF_MOD_SETTING_KIND_STRING;
		value = g_variant_ref_sink(g_variant_new_string(value_type == G_TYPE_STRING ? json_node_get_string(node)
		                                                                          : ""));
	} else if (strcmp(type, "ColorKey") == 0 || strcmp(type, "TupleIntKey") == 0 ||
	           strcmp(type, "TupleFloatKey") == 0) {
		g_autofree gchar *text = NULL;

		if (node != NULL)
			text = strcmp(type, "ColorKey") == 0 ? color_text(node)
			                                     : tuple_text(node, strcmp(type, "TupleIntKey") == 0);
		if (text == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a %s's value does not read", key, type);
			return NULL;
		}
		kind = LF_MOD_SETTING_KIND_STRING;
		value = g_variant_ref_sink(g_variant_new_string(text));
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: key type %s is not known", key, type);
		return NULL;
	}
	/* the window's label: the key, a slider's range after it */
	if ((kind == LF_MOD_SETTING_KIND_INT || kind == LF_MOD_SETTING_KIND_FLOAT) &&
	    minimum > -G_MAXDOUBLE && maximum < G_MAXDOUBLE) {
		gchar low[G_ASCII_DTOSTR_BUF_SIZE];
		gchar high[G_ASCII_DTOSTR_BUF_SIZE];

		label = g_strdup_printf("%s (%s-%s)", key, g_ascii_formatd(low, sizeof(low), "%g", minimum),
		                        g_ascii_formatd(high, sizeof(high), "%g", maximum));
	}
	return lf_mod_setting_new(name, kind, label != NULL ? label : key, description, value, minimum, maximum,
	                          (const gchar * const *)choices, error);
}

/* the bundle's modsettings, read into @state once */
static void
parse_settings(State *state)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonNode) root = NULL;
	LfDfmodAsset *asset;
	JsonNode *sections;
	const gchar *data;
	gsize size;
	guint s;

	if (state->parsed)
		return;
	state->parsed = TRUE;
	asset = lf_dfmod_find_text(state->owner, "modsettings");
	if (asset == NULL)
		return;
	bytes = lf_dfmod_load_bytes(state->owner, asset, &error);
	data = bytes != NULL ? (const gchar *)g_bytes_get_data(bytes, &size) : NULL;
	root = data != NULL ? lf_dfmod_parse_json_lenient(data, size, &error) : NULL;
	if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root)) {
		g_message("dfmod settings: %s: modsettings does not read%s%s", state->id, error != NULL ? ": " : "",
		          error != NULL ? error->message : "");
		return;
	}
	sections = json_object_get_member(json_node_get_object(root), "Sections");
	if (sections == NULL || !JSON_NODE_HOLDS_ARRAY(sections)) {
		g_message("dfmod settings: %s: modsettings has no Sections", state->id);
		return;
	}

	/* --- every key of every section, "Section.Key" --- */
	for (s = 0; s < json_array_get_length(json_node_get_array(sections)); s++) {
		JsonNode *section;
		JsonNode *keys;
		const gchar *section_name;
		guint k;

		section = json_array_get_element(json_node_get_array(sections), s);
		if (!JSON_NODE_HOLDS_OBJECT(section))
			continue;
		section_name = member_string(json_node_get_object(section), "Name");
		if (section_name == NULL)
			section_name = "";
		keys = json_object_get_member(json_node_get_object(section), "Keys");
		if (keys == NULL || !JSON_NODE_HOLDS_ARRAY(keys))
			continue;
		for (k = 0; k < json_array_get_length(json_node_get_array(keys)); k++) {
			g_autoptr(GError) bad = NULL;
			g_autofree gchar *name = NULL;
			JsonNode *one;
			const gchar *key;
			LfModSetting *setting;
			Entry entry;

			one = json_array_get_element(json_node_get_array(keys), k);
			key = JSON_NODE_HOLDS_OBJECT(one) ? member_string(json_node_get_object(one), "Name") : NULL;
			if (key == NULL || key[0] == '\0') {
				g_message("dfmod settings: %s: a key of section '%s' has no name", state->id, section_name);
				continue;
			}
			name = section_name[0] != '\0' ? g_strconcat(section_name, ".", key, NULL) : g_strdup(key);
			if (lf_dfmod_find_setting(state->owner, section_name, key) != NULL) {
				g_message("dfmod settings: %s: %s is declared twice; the first counts", state->id, name);
				continue;
			}
			setting = parse_key(json_node_get_object(one), name, key, &bad);
			if (setting == NULL) {
				g_message("dfmod settings: %s: %s left out (%s)", state->id, name, bad->message);
				continue;
			}
			entry.setting = setting;
			entry.section = g_strdup(section_name);
			entry.key = g_strdup(key);
			g_array_append_val(state->entries, entry);
			g_ptr_array_add(state->schema, lf_mod_setting_ref(setting));
		}
	}
}

/* ------------------------------------------------------------------ */
/* the private hooks of LfDfmod                                       */
/* ------------------------------------------------------------------ */

void
lf_dfmod_settings_class_init(GObjectClass *klass)
{
	/**
	 * LfDfmod::setting-changed:
	 * @dfmod: the bundle
	 * @section: the key's section ("" without one)
	 * @key: the key
	 *
	 * The player's value of one of the bundle's settings changed in its
	 * store (lf_dfmod_set_setting(), the settings window, a script, a
	 * store load or reset).  Consumers that can apply it live connect
	 * here.
	 */
	signals[SIGNAL_SETTING_CHANGED] = g_signal_new("setting-changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_STRING);
}

void
lf_dfmod_settings_opened(LfDfmod *self)
{
	g_autoptr(LfModSettings) store = NULL;
	GWeakRef *ref;
	guint i;

	/* --- join the registry (dropping the bundles gone since) --- */
	ref = g_new0(GWeakRef, 1);
	g_weak_ref_init(ref, self);
	G_LOCK(registry);
	if (live_bundles == NULL)
		live_bundles = g_ptr_array_new_with_free_func(weak_ref_free);
	for (i = live_bundles->len; i > 0; i--) {
		g_autoptr(GObject) alive = NULL;

		alive = (GObject *)g_weak_ref_get((GWeakRef *)g_ptr_array_index(live_bundles, i - 1));
		if (alive == NULL)
			g_ptr_array_remove_index_fast(live_bundles, i - 1);
	}
	g_ptr_array_add(live_bundles, ref);
	store = default_store != NULL ? (LfModSettings *)g_object_ref(default_store) : NULL;
	G_UNLOCK(registry);

	/* --- the default store takes it at once --- */
	if (store != NULL)
		lf_dfmod_set_settings_store(self, store);
}

/* ------------------------------------------------------------------ */
/* public API                                                         */
/* ------------------------------------------------------------------ */

const gchar *
lf_dfmod_get_settings_id(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	return state_of(self)->id;
}

GPtrArray *
lf_dfmod_get_settings(LfDfmod *self)
{
	State *state;

	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	state = state_of(self);
	parse_settings(state);
	return state->schema;
}

/* the entry of @section / @key, NULL without one */
static Entry *
find_entry(
	State       *state,
	const gchar *section,
	const gchar *key
){
	guint i;

	for (i = 0; i < state->entries->len; i++) {
		Entry *entry;

		entry = &g_array_index(state->entries, Entry, i);
		if (strcmp(entry->key, key) == 0 && (section == NULL || strcmp(entry->section, section) == 0))
			return entry;
	}
	return NULL;
}

LfModSetting *
lf_dfmod_find_setting(
	LfDfmod     *self,
	const gchar *section,
	const gchar *key
){
	State *state;
	Entry *entry;

	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	state = state_of(self);
	parse_settings(state);
	entry = find_entry(state, section, key);
	return entry != NULL ? entry->setting : NULL;
}

GVariant *
lf_dfmod_get_setting(
	LfDfmod     *self,
	const gchar *section,
	const gchar *key
){
	LfModSetting *setting;
	State *state;
	GVariant *value;

	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	setting = lf_dfmod_find_setting(self, section, key);
	if (setting == NULL)
		return NULL;
	/* the player's value (the store checked it when it read it), else the default */
	state = state_of(self);
	value = state->store != NULL
	        ? lf_mod_settings_get_value(state->store, state->id, lf_mod_setting_get_name(setting)) : NULL;
	return value != NULL ? value : lf_mod_setting_get_default(setting);
}

gboolean
lf_dfmod_get_setting_boolean(
	LfDfmod     *self,
	const gchar *section,
	const gchar *key,
	gboolean     fallback
){
	GVariant *value;

	g_return_val_if_fail(LF_IS_DFMOD(self), fallback);
	g_return_val_if_fail(key != NULL, fallback);

	value = lf_dfmod_get_setting(self, section, key);
	if (value == NULL || !g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN))
		return fallback;
	return g_variant_get_boolean(value);
}

gint64
lf_dfmod_get_setting_int(
	LfDfmod     *self,
	const gchar *section,
	const gchar *key,
	gint64       fallback
){
	LfModSetting *setting;
	GVariant *value;

	g_return_val_if_fail(LF_IS_DFMOD(self), fallback);
	g_return_val_if_fail(key != NULL, fallback);

	setting = lf_dfmod_find_setting(self, section, key);
	value = setting != NULL ? lf_dfmod_get_setting(self, section, key) : NULL;
	if (value == NULL)
		return fallback;
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		return g_variant_get_int64(value);
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
		return (gint64)CLAMP(g_variant_get_double(value), -9.0e15, 9.0e15);
	if (lf_mod_setting_get_kind(setting) == LF_MOD_SETTING_KIND_ENUM) {
		const gchar * const *choices;
		gint64 i;

		/* a MultipleChoiceKey: the index, as Daggerfall Unity stores it */
		choices = lf_mod_setting_get_choices(setting);
		for (i = 0; choices != NULL && choices[i] != NULL; i++) {
			if (g_strcmp0(choices[i], g_variant_get_string(value, NULL)) == 0)
				return i;
		}
	}
	return fallback;
}

gdouble
lf_dfmod_get_setting_double(
	LfDfmod     *self,
	const gchar *section,
	const gchar *key,
	gdouble      fallback
){
	GVariant *value;

	g_return_val_if_fail(LF_IS_DFMOD(self), fallback);
	g_return_val_if_fail(key != NULL, fallback);

	value = lf_dfmod_get_setting(self, section, key);
	if (value != NULL && g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
		return g_variant_get_double(value);
	if (value != NULL && g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		return (gdouble)g_variant_get_int64(value);
	return fallback;
}

gchar *
lf_dfmod_get_setting_string(
	LfDfmod     *self,
	const gchar *section,
	const gchar *key
){
	LfModSetting *setting;
	GVariant *value;

	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	setting = lf_dfmod_find_setting(self, section, key);
	value = setting != NULL ? lf_dfmod_get_setting(self, section, key) : NULL;
	return value != NULL ? lf_mod_setting_format_value(setting, value) : NULL;
}

gboolean
lf_dfmod_set_setting(
	LfDfmod      *self,
	const gchar  *section,
	const gchar  *key,
	GVariant     *value,
	GError      **error
){
	g_autoptr(GVariant) owned = NULL;
	LfModSetting *setting;
	State *state;

	g_return_val_if_fail(LF_IS_DFMOD(self), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);
	g_return_val_if_fail(value != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* a floating value is consumed on every path, the refusals included */
	owned = g_variant_ref_sink(value);
	setting = lf_dfmod_find_setting(self, section, key);
	state = state_of(self);
	if (setting == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s has no setting %s%s%s", state->id,
		            section != NULL ? section : "", section != NULL ? "." : "", key);
		return FALSE;
	}
	if (state->store == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: no settings store to keep the value in",
		            state->id);
		return FALSE;
	}
	return lf_mod_settings_set_value(state->store, state->id, lf_mod_setting_get_name(setting), value, error);
}

void
lf_dfmod_set_settings_store(
	LfDfmod       *self,
	LfModSettings *store
){
	GHashTable *ids;
	State *state;
	guint count;

	g_return_if_fail(LF_IS_DFMOD(self));
	g_return_if_fail(store == NULL || LF_IS_MOD_SETTINGS(store));

	state = state_of(self);
	if (state->store == store)
		return;
	detach(state);
	parse_settings(state);
	if (store == NULL || state->schema->len == 0)
		return;

	/* --- the first bundle of the id registers it; the store applies
	 * the values its file holds for it --- */
	state->store = (LfModSettings *)g_object_ref(store);
	ids = store_ids(store);
	count = GPOINTER_TO_UINT(g_hash_table_lookup(ids, state->id));
	if (count == 0) {
		lf_mod_settings_register_mod(store, state->id, state->schema);
		lf_mod_settings_set_title(store, state->id, lf_dfmod_get_title(self));
	}
	g_hash_table_replace(ids, g_strdup(state->id), GUINT_TO_POINTER(count + 1));
	state->changed_id = g_signal_connect(store, "changed", G_CALLBACK(on_store_changed), state);
}

LfModSettings *
lf_dfmod_get_settings_store(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	return state_of(self)->store;
}

void
lf_dfmod_set_default_settings_store(LfModSettings *store)
{
	g_autoptr(GPtrArray) bundles = NULL;
	guint i;

	g_return_if_fail(store == NULL || LF_IS_MOD_SETTINGS(store));

	/* --- swap the store, then collect the open bundles --- */
	bundles = g_ptr_array_new_with_free_func(g_object_unref);
	G_LOCK(registry);
	g_set_weak_pointer(&default_store, store);
	for (i = 0; live_bundles != NULL && i < live_bundles->len; i++) {
		GObject *alive;

		alive = (GObject *)g_weak_ref_get((GWeakRef *)g_ptr_array_index(live_bundles, i));
		if (alive != NULL)
			g_ptr_array_add(bundles, alive);
	}
	G_UNLOCK(registry);

	/* --- every open bundle moves to it (outside the lock: registering
	 * emits nothing, but the store's file values apply) --- */
	for (i = 0; i < bundles->len; i++)
		lf_dfmod_set_settings_store(LF_DFMOD(g_ptr_array_index(bundles, i)), store);
}

LfModSettings *
lf_dfmod_get_default_settings_store(void)
{
	LfModSettings *store;

	G_LOCK(registry);
	store = default_store;
	G_UNLOCK(registry);
	return store;
}

LfDfmod *
lf_dfmod_lookup(const gchar *settings_id)
{
	LfDfmod *found;
	guint i;

	g_return_val_if_fail(settings_id != NULL, NULL);

	found = NULL;
	G_LOCK(registry);
	for (i = live_bundles != NULL ? live_bundles->len : 0; i > 0 && found == NULL; i--) {
		GObject *alive;

		/* the latest opened first, as the VFS searches */
		alive = (GObject *)g_weak_ref_get((GWeakRef *)g_ptr_array_index(live_bundles, i - 1));
		if (alive == NULL)
			continue;
		if (g_str_has_prefix(settings_id, LF_DFMOD_SETTINGS_ID_PREFIX) &&
		    g_strcmp0(lf_dfmod_get_name(LF_DFMOD(alive)), settings_id + strlen(LF_DFMOD_SETTINGS_ID_PREFIX)) == 0)
			found = LF_DFMOD(alive);
		else
			g_object_unref(alive);
	}
	G_UNLOCK(registry);
	return found;
}
