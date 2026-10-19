/*
 * lf-loot-filter.c - the loot filter: ordered rules over looted items
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.4.  The enums, the rule record, the filter object with its
 * evaluation, and the YAML reading and writing.  Presets and the profile
 * files are in lf-loot-filter-profiles.c, the item classification in
 * lf-loot-item.c.  See docs/items/loot-filter.org.
 *
 * Evaluation order: the filter's switch (off: show), the rules in order
 * (first enabled match wins), the default action, the decision hook
 * (a mod may change the action), and last the safety lift: quest items
 * and gold are never hidden or left behind.
 */

#include "librefall.h"
#include "loot/lf-loot-filter.h"

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

/* ------------------------------------------------------------------ */
/* enums                                                                */
/* ------------------------------------------------------------------ */

G_DEFINE_ENUM_TYPE(LfLootAction, lf_loot_action,
	G_DEFINE_ENUM_VALUE(LF_LOOT_ACTION_TAKE, "take"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_ACTION_SHOW, "show"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_ACTION_HIDE, "hide"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_ACTION_LEAVE, "leave"))

G_DEFINE_ENUM_TYPE(LfLootTri, lf_loot_tri,
	G_DEFINE_ENUM_VALUE(LF_LOOT_TRI_ANY, "any"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_TRI_YES, "yes"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_TRI_NO, "no"))

G_DEFINE_ENUM_TYPE(LfLootKind, lf_loot_kind,
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_WEAPON, "weapon"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_ARMOR, "armor"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_CLOTHING, "clothing"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_JEWELLERY, "jewellery"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_MAGIC_ITEM, "magic-item"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_ARTIFACT, "artifact"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_BOOK, "book"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_POTION, "potion"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_INGREDIENT, "ingredient"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_GEM, "gem"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_QUEST, "quest"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_GOLD, "gold"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_CURRENCY, "currency"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_MAP, "map"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_DEED, "deed"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_DECOR, "decor"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_MISC, "misc"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_KIND_MATERIAL, "material"))

G_DEFINE_ENUM_TYPE(LfLootSlot, lf_loot_slot,
	G_DEFINE_ENUM_VALUE(LF_LOOT_SLOT_HEAD, "head"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_SLOT_CHEST, "chest"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_SLOT_ARM, "arm"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_SLOT_GLOVES, "gloves"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_SLOT_LEGS, "legs"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_SLOT_FEET, "feet"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_SLOT_CLOAK, "cloak"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_SLOT_HAND, "hand"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_SLOT_AMULET, "amulet"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_SLOT_RING, "ring"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_SLOT_BRACELET, "bracelet"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_SLOT_BRACER, "bracer"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_SLOT_MARK, "mark"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_SLOT_CRYSTAL, "crystal"))

G_DEFINE_FLAGS_TYPE(LfLootCondition, lf_loot_condition,
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_TIER_MIN, "tier-min"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_TIER_MAX, "tier-max"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_VALUE_MIN, "value-min"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_VALUE_MAX, "value-max"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_WEIGHT_MIN, "weight-min"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_WEIGHT_MAX, "weight-max"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_PER_WEIGHT_MIN, "value-per-weight-min"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_PER_WEIGHT_MAX, "value-per-weight-max"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_KINDS, "kinds"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_SLOTS, "slots"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_MATERIALS, "materials"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_ARMOR_WEIGHTS, "armor-weights"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_ENCHANTED, "enchanted"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_TEXT, "text"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_NEW_APPEARANCE, "new-appearance"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_USABLE, "usable"),
	G_DEFINE_ENUM_VALUE(LF_LOOT_COND_PREDICATES, "predicates"))

/* ------------------------------------------------------------------ */
/* LfLootRule                                                           */
/* ------------------------------------------------------------------ */

G_DEFINE_BOXED_TYPE(LfLootRule, lf_loot_rule, lf_loot_rule_ref, lf_loot_rule_unref)

LfLootRule *
lf_loot_rule_new(
	const gchar  *name,
	LfLootAction  action
){
	LfLootRule *self;

	self = g_new0(LfLootRule, 1);
	self->ref_count = 1;
	self->name = g_strdup(name != NULL ? name : "");
	self->enabled = TRUE;
	self->action = action;
	self->sound = -1;
	self->tier_min = -1;
	self->tier_max = -1;
	return self;
}

LfLootRule *
lf_loot_rule_ref(LfLootRule *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_loot_rule_unref(LfLootRule *self)
{
	if (self == NULL)
		return;
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->name);
	g_free(self->text);
	g_clear_pointer(&self->materials, g_ptr_array_unref);
	g_clear_pointer(&self->predicates, g_ptr_array_unref);
	g_free(self);
}

/* a deep copy of a string array, NULL stays NULL */
static GPtrArray *
strings_copy(GPtrArray *source)
{
	GPtrArray *copy;
	guint i;

	if (source == NULL)
		return NULL;
	copy = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < source->len; i++)
		g_ptr_array_add(copy, g_strdup((const gchar *)g_ptr_array_index(source, i)));
	return copy;
}

LfLootRule *
lf_loot_rule_copy(const LfLootRule *self)
{
	LfLootRule *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = g_new0(LfLootRule, 1);
	*copy = *self;
	copy->ref_count = 1;
	copy->name = g_strdup(self->name);
	copy->text = g_strdup(self->text);
	copy->materials = strings_copy(self->materials);
	copy->predicates = strings_copy(self->predicates);
	return copy;
}

/* sets or clears one condition bit */
static void
condition_set(
	LfLootRule *self,
	guint       bit,
	gboolean    on
){
	if (on)
		self->conditions |= bit;
	else
		self->conditions &= ~bit;
}

void
lf_loot_rule_set_tier_range(
	LfLootRule *self,
	gint        min,
	gint        max
){
	g_return_if_fail(self != NULL);

	self->tier_min = min >= 0 ? MIN(min, (gint)LF_ITEM_TIER_ARTIFACT) : -1;
	self->tier_max = max >= 0 ? MIN(max, (gint)LF_ITEM_TIER_ARTIFACT) : -1;
	condition_set(self, LF_LOOT_COND_TIER_MIN, self->tier_min >= 0);
	condition_set(self, LF_LOOT_COND_TIER_MAX, self->tier_max >= 0);
}

void
lf_loot_rule_set_value_range(
	LfLootRule *self,
	gdouble     min,
	gdouble     max
){
	g_return_if_fail(self != NULL);

	self->value_min = min;
	self->value_max = max;
	condition_set(self, LF_LOOT_COND_VALUE_MIN, min >= 0.0);
	condition_set(self, LF_LOOT_COND_VALUE_MAX, max >= 0.0);
}

void
lf_loot_rule_set_weight_range(
	LfLootRule *self,
	gdouble     min,
	gdouble     max
){
	g_return_if_fail(self != NULL);

	self->weight_min = min;
	self->weight_max = max;
	condition_set(self, LF_LOOT_COND_WEIGHT_MIN, min >= 0.0);
	condition_set(self, LF_LOOT_COND_WEIGHT_MAX, max >= 0.0);
}

void
lf_loot_rule_set_per_weight_range(
	LfLootRule *self,
	gdouble     min,
	gdouble     max
){
	g_return_if_fail(self != NULL);

	self->per_weight_min = min;
	self->per_weight_max = max;
	condition_set(self, LF_LOOT_COND_PER_WEIGHT_MIN, min >= 0.0);
	condition_set(self, LF_LOOT_COND_PER_WEIGHT_MAX, max >= 0.0);
}

void
lf_loot_rule_set_kinds(
	LfLootRule *self,
	guint       mask
){
	g_return_if_fail(self != NULL);

	self->kinds = mask;
	condition_set(self, LF_LOOT_COND_KINDS, mask != 0);
}

void
lf_loot_rule_set_slots(
	LfLootRule *self,
	guint       mask
){
	g_return_if_fail(self != NULL);

	self->slots = mask;
	condition_set(self, LF_LOOT_COND_SLOTS, mask != 0);
}

void
lf_loot_rule_set_armor_weights(
	LfLootRule *self,
	guint       mask
){
	g_return_if_fail(self != NULL);

	self->armor_weights = mask;
	condition_set(self, LF_LOOT_COND_ARMOR_WEIGHTS, mask != 0);
}

/* replaces a string list condition by a copy of a NULL-terminated vector */
static void
strings_set(
	LfLootRule          *self,
	GPtrArray          **slot,
	guint                bit,
	const gchar *const  *values
){
	guint i;

	g_clear_pointer(slot, g_ptr_array_unref);
	if (values != NULL && values[0] != NULL) {
		*slot = g_ptr_array_new_with_free_func(g_free);
		for (i = 0; values[i] != NULL; i++)
			g_ptr_array_add(*slot, g_strdup(values[i]));
	}
	condition_set(self, bit, *slot != NULL);
}

void
lf_loot_rule_set_materials(
	LfLootRule         *self,
	const gchar *const *materials
){
	g_return_if_fail(self != NULL);

	strings_set(self, &self->materials, LF_LOOT_COND_MATERIALS, materials);
}

void
lf_loot_rule_set_predicates(
	LfLootRule         *self,
	const gchar *const *predicates
){
	g_return_if_fail(self != NULL);

	strings_set(self, &self->predicates, LF_LOOT_COND_PREDICATES, predicates);
}

void
lf_loot_rule_set_enchanted(
	LfLootRule *self,
	LfLootTri   value
){
	g_return_if_fail(self != NULL);

	self->enchanted = value;
	condition_set(self, LF_LOOT_COND_ENCHANTED, value != LF_LOOT_TRI_ANY);
}

void
lf_loot_rule_set_new_appearance(
	LfLootRule *self,
	LfLootTri   value
){
	g_return_if_fail(self != NULL);

	self->new_appearance = value;
	condition_set(self, LF_LOOT_COND_NEW_APPEARANCE, value != LF_LOOT_TRI_ANY);
}

void
lf_loot_rule_set_usable(
	LfLootRule *self,
	LfLootTri   value
){
	g_return_if_fail(self != NULL);

	self->usable = value;
	condition_set(self, LF_LOOT_COND_USABLE, value != LF_LOOT_TRI_ANY);
}

void
lf_loot_rule_set_text(
	LfLootRule  *self,
	const gchar *text
){
	g_return_if_fail(self != NULL);

	g_free(self->text);
	self->text = (text != NULL && text[0] != '\0') ? g_strdup(text) : NULL;
	condition_set(self, LF_LOOT_COND_TEXT, self->text != NULL);
}

void
lf_loot_rule_set_color(
	LfLootRule *self,
	gboolean    has_color,
	gfloat      red,
	gfloat      green,
	gfloat      blue
){
	g_return_if_fail(self != NULL);

	self->has_color = has_color;
	self->color[0] = CLAMP(red, 0.0f, 1.0f);
	self->color[1] = CLAMP(green, 0.0f, 1.0f);
	self->color[2] = CLAMP(blue, 0.0f, 1.0f);
}

/* --- describing --- */

/* "1000" for whole numbers, "2.5" otherwise */
static void
append_number(
	GString *out,
	gdouble  value
){
	if (value == floor(value))
		g_string_append_printf(out, "%.0f", value);
	else
		g_string_append_printf(out, "%.1f", value);
}

/* appends ", " unless @out is empty */
static void
append_sep(GString *out)
{
	if (out->len > 0)
		g_string_append(out, ", ");
}

/* appends the nicks of the bits set in @mask, joined with "/" */
static void
append_mask(
	GString *out,
	GType    type,
	guint    mask
){
	const gchar *nick;
	gboolean first;
	gint i;

	first = TRUE;
	for (i = 0; i < 32; i++) {
		if ((mask & (1u << i)) == 0)
			continue;
		nick = lf_enum_to_nick(type, i);
		if (nick == NULL)
			continue;
		g_string_append_printf(out, "%s%s", first ? "" : "/", nick);
		first = FALSE;
	}
}

gchar *
lf_loot_rule_describe(const LfLootRule *self)
{
	GString *out;
	guint i;

	g_return_val_if_fail(self != NULL, NULL);

	out = g_string_new(NULL);
	if ((self->conditions & LF_LOOT_COND_TIER_MIN) != 0) {
		append_sep(out);
		g_string_append_printf(out, "tier >= %s", lf_enum_to_nick(LF_TYPE_ITEM_TIER, self->tier_min));
	}
	if ((self->conditions & LF_LOOT_COND_TIER_MAX) != 0) {
		append_sep(out);
		g_string_append_printf(out, "tier <= %s", lf_enum_to_nick(LF_TYPE_ITEM_TIER, self->tier_max));
	}
	if ((self->conditions & LF_LOOT_COND_VALUE_MIN) != 0) {
		append_sep(out);
		g_string_append(out, "value >= ");
		append_number(out, self->value_min);
	}
	if ((self->conditions & LF_LOOT_COND_VALUE_MAX) != 0) {
		append_sep(out);
		g_string_append(out, "value <= ");
		append_number(out, self->value_max);
	}
	if ((self->conditions & LF_LOOT_COND_WEIGHT_MIN) != 0) {
		append_sep(out);
		g_string_append(out, "weight >= ");
		append_number(out, self->weight_min);
	}
	if ((self->conditions & LF_LOOT_COND_WEIGHT_MAX) != 0) {
		append_sep(out);
		g_string_append(out, "weight <= ");
		append_number(out, self->weight_max);
	}
	if ((self->conditions & LF_LOOT_COND_PER_WEIGHT_MIN) != 0) {
		append_sep(out);
		g_string_append(out, "gold/kg >= ");
		append_number(out, self->per_weight_min);
	}
	if ((self->conditions & LF_LOOT_COND_PER_WEIGHT_MAX) != 0) {
		append_sep(out);
		g_string_append(out, "gold/kg <= ");
		append_number(out, self->per_weight_max);
	}
	if ((self->conditions & LF_LOOT_COND_KINDS) != 0) {
		append_sep(out);
		append_mask(out, LF_TYPE_LOOT_KIND, self->kinds);
	}
	if ((self->conditions & LF_LOOT_COND_SLOTS) != 0) {
		append_sep(out);
		g_string_append(out, "slot ");
		append_mask(out, LF_TYPE_LOOT_SLOT, self->slots);
	}
	if ((self->conditions & LF_LOOT_COND_MATERIALS) != 0 && self->materials != NULL) {
		append_sep(out);
		for (i = 0; i < self->materials->len; i++)
			g_string_append_printf(out, "%s%s", i > 0 ? "/" : "",
			                       (const gchar *)g_ptr_array_index(self->materials, i));
	}
	if ((self->conditions & LF_LOOT_COND_ARMOR_WEIGHTS) != 0) {
		append_sep(out);
		append_mask(out, LF_TYPE_ARMOR_WEIGHT, self->armor_weights);
		g_string_append(out, " armor");
	}
	if ((self->conditions & LF_LOOT_COND_ENCHANTED) != 0) {
		append_sep(out);
		g_string_append(out, self->enchanted == LF_LOOT_TRI_YES ? "enchanted" : "not enchanted");
	}
	if ((self->conditions & LF_LOOT_COND_TEXT) != 0 && self->text != NULL) {
		append_sep(out);
		g_string_append_printf(out, "name has \"%s\"", self->text);
	}
	if ((self->conditions & LF_LOOT_COND_NEW_APPEARANCE) != 0) {
		append_sep(out);
		g_string_append(out, self->new_appearance == LF_LOOT_TRI_YES ? "new look" : "known look");
	}
	if ((self->conditions & LF_LOOT_COND_USABLE) != 0) {
		append_sep(out);
		g_string_append(out, self->usable == LF_LOOT_TRI_YES ? "usable" : "not usable");
	}
	if ((self->conditions & LF_LOOT_COND_PREDICATES) != 0 && self->predicates != NULL) {
		append_sep(out);
		for (i = 0; i < self->predicates->len; i++)
			g_string_append_printf(out, "%s%s", i > 0 ? "+" : "",
			                       (const gchar *)g_ptr_array_index(self->predicates, i));
	}
	if (out->len == 0)
		g_string_append(out, "everything");
	return g_string_free(out, FALSE);
}

/* ------------------------------------------------------------------ */
/* LfLootDecision                                                       */
/* ------------------------------------------------------------------ */

G_DEFINE_BOXED_TYPE(LfLootDecision, lf_loot_decision, lf_loot_decision_copy, lf_loot_decision_free)

LfLootDecision *
lf_loot_decision_copy(const LfLootDecision *self)
{
	LfLootDecision *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = g_new0(LfLootDecision, 1);
	*copy = *self;
	copy->rule_name = g_strdup(self->rule_name);
	return copy;
}

void
lf_loot_decision_free(LfLootDecision *self)
{
	if (self == NULL)
		return;
	g_free(self->rule_name);
	g_free(self);
}

/* ------------------------------------------------------------------ */
/* LfLootFilter                                                         */
/* ------------------------------------------------------------------ */

typedef struct {
	LfLootItemFunc  func;
	gpointer        data;
	GDestroyNotify  destroy;
} ItemTest;

struct _LfLootFilter {
	GObject       parent_instance;

	gchar        *name;
	LfLootAction  default_action;
	gboolean      enabled;
	gboolean      show_hidden;
	GPtrArray    *rules;          /* LfLootRule, owned */
	LfHookBus    *hooks;          /* owned, nullable */
	ItemTest      usable;
	ItemTest      appearance;
};

G_DEFINE_FINAL_TYPE(LfLootFilter, lf_loot_filter, G_TYPE_OBJECT)

enum {
	PROP_0,
	PROP_NAME,
	PROP_DEFAULT_ACTION,
	PROP_ENABLED,
	PROP_SHOW_HIDDEN,
	N_PROPS
};

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint signals[N_SIGNALS];

static void
item_test_clear(ItemTest *test)
{
	if (test->destroy != NULL && test->data != NULL)
		test->destroy(test->data);
	memset(test, 0, sizeof(*test));
}

static void
lf_loot_filter_finalize(GObject *object)
{
	LfLootFilter *self;

	self = LF_LOOT_FILTER(object);
	g_free(self->name);
	g_clear_pointer(&self->rules, g_ptr_array_unref);
	g_clear_object(&self->hooks);
	item_test_clear(&self->usable);
	item_test_clear(&self->appearance);
	G_OBJECT_CLASS(lf_loot_filter_parent_class)->finalize(object);
}

static void
lf_loot_filter_get_property(
	GObject    *object,
	guint       prop_id,
	GValue     *value,
	GParamSpec *pspec
){
	LfLootFilter *self;

	self = LF_LOOT_FILTER(object);
	switch (prop_id) {
	case PROP_NAME:
		g_value_set_string(value, self->name);
		break;
	case PROP_DEFAULT_ACTION:
		g_value_set_enum(value, (gint)self->default_action);
		break;
	case PROP_ENABLED:
		g_value_set_boolean(value, self->enabled);
		break;
	case PROP_SHOW_HIDDEN:
		g_value_set_boolean(value, self->show_hidden);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

static void
lf_loot_filter_set_property(
	GObject      *object,
	guint         prop_id,
	const GValue *value,
	GParamSpec   *pspec
){
	LfLootFilter *self;

	self = LF_LOOT_FILTER(object);
	switch (prop_id) {
	case PROP_NAME:
		lf_loot_filter_set_name(self, g_value_get_string(value));
		break;
	case PROP_DEFAULT_ACTION:
		lf_loot_filter_set_default_action(self, (LfLootAction)g_value_get_enum(value));
		break;
	case PROP_ENABLED:
		lf_loot_filter_set_enabled(self, g_value_get_boolean(value));
		break;
	case PROP_SHOW_HIDDEN:
		lf_loot_filter_set_show_hidden(self, g_value_get_boolean(value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

static void
lf_loot_filter_class_init(LfLootFilterClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->finalize = lf_loot_filter_finalize;
	object_class->get_property = lf_loot_filter_get_property;
	object_class->set_property = lf_loot_filter_set_property;

	properties[PROP_NAME] = g_param_spec_string("name", NULL, "The profile's name", "classic",
	                                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_DEFAULT_ACTION] = g_param_spec_enum("default-action", NULL,
		"What happens to an item no rule matches", LF_TYPE_LOOT_ACTION, LF_LOOT_ACTION_SHOW,
		G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_ENABLED] = g_param_spec_boolean("enabled", NULL,
		"Whether the filter acts (off: everything is shown)", FALSE,
		G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	properties[PROP_SHOW_HIDDEN] = g_param_spec_boolean("show-hidden", NULL,
		"List hidden items anyway", FALSE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties(object_class, N_PROPS, properties);

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_loot_filter_init(LfLootFilter *self)
{
	self->name = g_strdup("classic");
	self->default_action = LF_LOOT_ACTION_SHOW;
	self->rules = g_ptr_array_new_with_free_func((GDestroyNotify)lf_loot_rule_unref);
}

/* tells listeners that something changed */
static void
changed(LfLootFilter *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

LfLootFilter *
lf_loot_filter_new(const gchar *name)
{
	LfLootFilter *self;

	self = (LfLootFilter *)g_object_new(LF_TYPE_LOOT_FILTER, NULL);
	if (name != NULL && name[0] != '\0') {
		g_free(self->name);
		self->name = g_strdup(name);
	}
	return self;
}

const gchar *
lf_loot_filter_get_name(LfLootFilter *self)
{
	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), NULL);

	return self->name;
}

void
lf_loot_filter_set_name(
	LfLootFilter *self,
	const gchar  *name
){
	g_return_if_fail(LF_IS_LOOT_FILTER(self));
	g_return_if_fail(name != NULL);

	if (g_strcmp0(self->name, name) == 0)
		return;
	g_free(self->name);
	self->name = g_strdup(name);
	g_object_notify_by_pspec(G_OBJECT(self), properties[PROP_NAME]);
	changed(self);
}

gboolean
lf_loot_filter_get_enabled(LfLootFilter *self)
{
	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), FALSE);

	return self->enabled;
}

void
lf_loot_filter_set_enabled(
	LfLootFilter *self,
	gboolean      enabled
){
	g_return_if_fail(LF_IS_LOOT_FILTER(self));

	if (self->enabled == (enabled != FALSE))
		return;
	self->enabled = enabled != FALSE;
	g_object_notify_by_pspec(G_OBJECT(self), properties[PROP_ENABLED]);
	changed(self);
}

gboolean
lf_loot_filter_get_show_hidden(LfLootFilter *self)
{
	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), FALSE);

	return self->show_hidden;
}

void
lf_loot_filter_set_show_hidden(
	LfLootFilter *self,
	gboolean      show_hidden
){
	g_return_if_fail(LF_IS_LOOT_FILTER(self));

	if (self->show_hidden == (show_hidden != FALSE))
		return;
	self->show_hidden = show_hidden != FALSE;
	g_object_notify_by_pspec(G_OBJECT(self), properties[PROP_SHOW_HIDDEN]);
	changed(self);
}

LfLootAction
lf_loot_filter_get_default_action(LfLootFilter *self)
{
	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), LF_LOOT_ACTION_SHOW);

	return self->default_action;
}

void
lf_loot_filter_set_default_action(
	LfLootFilter *self,
	LfLootAction  action
){
	g_return_if_fail(LF_IS_LOOT_FILTER(self));
	g_return_if_fail(action >= LF_LOOT_ACTION_TAKE && action <= LF_LOOT_ACTION_LEAVE);

	if (self->default_action == action)
		return;
	self->default_action = action;
	g_object_notify_by_pspec(G_OBJECT(self), properties[PROP_DEFAULT_ACTION]);
	changed(self);
}

void
lf_loot_filter_set_hooks(
	LfLootFilter *self,
	LfHookBus    *hooks
){
	g_return_if_fail(LF_IS_LOOT_FILTER(self));
	g_return_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks));

	g_set_object(&self->hooks, hooks);
}

void
lf_loot_filter_set_usable_func(
	LfLootFilter   *self,
	LfLootItemFunc  func,
	gpointer        user_data,
	GDestroyNotify  destroy
){
	g_return_if_fail(LF_IS_LOOT_FILTER(self));

	item_test_clear(&self->usable);
	self->usable.func = func;
	self->usable.data = user_data;
	self->usable.destroy = destroy;
}

void
lf_loot_filter_set_appearance_func(
	LfLootFilter   *self,
	LfLootItemFunc  func,
	gpointer        user_data,
	GDestroyNotify  destroy
){
	g_return_if_fail(LF_IS_LOOT_FILTER(self));

	item_test_clear(&self->appearance);
	self->appearance.func = func;
	self->appearance.data = user_data;
	self->appearance.destroy = destroy;
}

/* --- the rule list --- */

guint
lf_loot_filter_get_rule_count(LfLootFilter *self)
{
	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), 0);

	return self->rules->len;
}

LfLootRule *
lf_loot_filter_get_rule(
	LfLootFilter *self,
	guint         index
){
	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), NULL);

	return index < self->rules->len ? (LfLootRule *)g_ptr_array_index(self->rules, index) : NULL;
}

void
lf_loot_filter_rule_changed(LfLootFilter *self)
{
	g_return_if_fail(LF_IS_LOOT_FILTER(self));

	changed(self);
}

guint
lf_loot_filter_insert_rule(
	LfLootFilter *self,
	guint         index,
	LfLootRule   *rule
){
	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), 0);
	g_return_val_if_fail(rule != NULL, 0);

	index = MIN(index, self->rules->len);
	g_ptr_array_insert(self->rules, (gint)index, lf_loot_rule_ref(rule));
	changed(self);
	return index;
}

guint
lf_loot_filter_add_rule(
	LfLootFilter *self,
	LfLootRule   *rule
){
	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), 0);

	return lf_loot_filter_insert_rule(self, self->rules->len, rule);
}

gboolean
lf_loot_filter_remove_rule(
	LfLootFilter *self,
	guint         index
){
	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), FALSE);

	if (index >= self->rules->len)
		return FALSE;
	g_ptr_array_remove_index(self->rules, index);
	changed(self);
	return TRUE;
}

gboolean
lf_loot_filter_move_rule(
	LfLootFilter *self,
	guint         index,
	gint          delta
){
	LfLootRule *rule;
	gint target;

	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), FALSE);

	if (index >= self->rules->len)
		return FALSE;
	target = CLAMP((gint)index + delta, 0, (gint)self->rules->len - 1);
	if (target == (gint)index)
		return FALSE;

	/* lift it out and put it back at its new place */
	rule = lf_loot_rule_ref((LfLootRule *)g_ptr_array_index(self->rules, index));
	g_ptr_array_remove_index(self->rules, index);
	g_ptr_array_insert(self->rules, target, rule);
	changed(self);
	return TRUE;
}

gboolean
lf_loot_filter_set_rule_enabled(
	LfLootFilter *self,
	guint         index,
	gboolean      enabled
){
	LfLootRule *rule;

	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), FALSE);

	rule = lf_loot_filter_get_rule(self, index);
	if (rule == NULL)
		return FALSE;
	if (rule->enabled != (enabled != FALSE)) {
		rule->enabled = enabled != FALSE;
		changed(self);
	}
	return TRUE;
}

gint
lf_loot_filter_find_rule(
	LfLootFilter *self,
	const gchar  *name
){
	guint i;

	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), -1);
	g_return_val_if_fail(name != NULL, -1);

	for (i = 0; i < self->rules->len; i++)
		if (g_strcmp0(((LfLootRule *)g_ptr_array_index(self->rules, i))->name, name) == 0)
			return (gint)i;
	return -1;
}

void
lf_loot_filter_clear_rules(LfLootFilter *self)
{
	g_return_if_fail(LF_IS_LOOT_FILTER(self));

	if (self->rules->len == 0)
		return;
	g_ptr_array_set_size(self->rules, 0);
	changed(self);
}

void
lf_loot_filter_copy_from(
	LfLootFilter *self,
	LfLootFilter *other
){
	guint i;

	g_return_if_fail(LF_IS_LOOT_FILTER(self));
	g_return_if_fail(LF_IS_LOOT_FILTER(other));

	g_free(self->name);
	self->name = g_strdup(other->name);
	self->default_action = other->default_action;
	g_ptr_array_set_size(self->rules, 0);
	for (i = 0; i < other->rules->len; i++)
		g_ptr_array_add(self->rules, lf_loot_rule_copy((LfLootRule *)g_ptr_array_index(other->rules, i)));
	g_object_notify_by_pspec(G_OBJECT(self), properties[PROP_NAME]);
	g_object_notify_by_pspec(G_OBJECT(self), properties[PROP_DEFAULT_ACTION]);
	changed(self);
}

gboolean
lf_loot_filter_applies_to(LfContainerKind kind)
{
	return kind == LF_CONTAINER_KIND_RANDOM_TREASURE || kind == LF_CONTAINER_KIND_CORPSE;
}

/* ------------------------------------------------------------------ */
/* evaluation                                                           */
/* ------------------------------------------------------------------ */

/* the tier a rule compares: classic loot counts as common */
static gint
effective_tier(LfItem *item)
{
	LfItemTier tier;

	tier = lf_item_get_tier(item);
	return tier == LF_ITEM_TIER_NONE ? (gint)LF_ITEM_TIER_COMMON : (gint)tier;
}

/* the worth of the whole stack: gold counts as its amount */
static gdouble
stack_value(
	LfItem     *item,
	LfLootKind  kind
){
	if (kind == LF_LOOT_KIND_GOLD)
		return (gdouble)lf_item_get_stack_count(item);
	return (gdouble)lf_item_get_value(item) * (gdouble)MAX(lf_item_get_stack_count(item), 1);
}

/* gold per kilogram: weightless things are infinitely good when worth something */
static gdouble
value_per_weight(
	gdouble value,
	gdouble weight
){
	if (weight <= 0.0001)
		return value > 0.0 ? G_MAXDOUBLE : 0.0;
	return value / weight;
}

/* the item's facts as hook event fields (predicate and decision hooks) */
static void
fill_event(
	LfHookEvent *event,
	LfItem      *item,
	LfLootKind   kind
){
	g_autofree gchar *name = NULL;
	const gchar *material;

	name = lf_item_get_name(item);
	lf_hook_event_set_subject(event, G_OBJECT(item));
	lf_hook_event_set_int(event, "uid", (gint64)lf_item_get_uid(item));
	lf_hook_event_set_string(event, "name", name);
	lf_hook_event_set_string(event, "kind", lf_enum_to_nick(LF_TYPE_LOOT_KIND, (gint)kind));
	lf_hook_event_set_string(event, "tier", lf_enum_to_nick(LF_TYPE_ITEM_TIER, effective_tier(item)));
	lf_hook_event_set_int(event, "count", lf_item_get_stack_count(item));
	lf_hook_event_set_double(event, "value", stack_value(item, kind));
	lf_hook_event_set_double(event, "weight", lf_item_get_weight(item));
	material = lf_loot_item_material(item);
	if (material != NULL)
		lf_hook_event_set_string(event, "material", material);
}

/* asks the hook bus whether a custom predicate holds for the item */
static gboolean
custom_predicate(
	LfLootFilter *self,
	const gchar  *predicate,
	LfItem       *item,
	LfLootKind    kind
){
	g_autoptr(LfHookEvent) event = NULL;

	if (self->hooks == NULL ||
	    lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_LOOT_FILTER_PREDICATE) == 0)
		return FALSE;
	event = lf_hook_event_new(LF_HOOK_LOOT_FILTER_PREDICATE);
	fill_event(event, item, kind);
	lf_hook_event_set_string(event, "predicate", predicate);
	lf_hook_bus_emit(self->hooks, event);
	return lf_hook_event_get_decision(event) == LF_HOOK_DECISION_ALLOW;
}

/* a yes / no condition against a fact */
static gboolean
tri_holds(
	LfLootTri value,
	gboolean  fact
){
	return value == LF_LOOT_TRI_ANY || (value == LF_LOOT_TRI_YES) == (fact != FALSE);
}

gboolean
lf_loot_filter_rule_matches(
	LfLootFilter     *self,
	const LfLootRule *rule,
	LfItem           *item
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *folded_name = NULL;
	g_autofree gchar *folded_text = NULL;
	LfLootKind kind;
	LfLootSlot slot;
	const gchar *material;
	gdouble value;
	gdouble weight;
	guint conditions;
	guint i;
	gboolean found;

	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), FALSE);
	g_return_val_if_fail(rule != NULL, FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	conditions = rule->conditions;
	if (conditions == 0)
		return TRUE;
	kind = lf_loot_classify_item(item);

	/* --- rarity --- */
	if ((conditions & LF_LOOT_COND_TIER_MIN) != 0 && effective_tier(item) < rule->tier_min)
		return FALSE;
	if ((conditions & LF_LOOT_COND_TIER_MAX) != 0 && effective_tier(item) > rule->tier_max)
		return FALSE;

	/* --- worth and weight --- */
	value = stack_value(item, kind);
	weight = lf_item_get_weight(item);
	if ((conditions & LF_LOOT_COND_VALUE_MIN) != 0 && value < rule->value_min)
		return FALSE;
	if ((conditions & LF_LOOT_COND_VALUE_MAX) != 0 && value > rule->value_max)
		return FALSE;
	if ((conditions & LF_LOOT_COND_WEIGHT_MIN) != 0 && weight < rule->weight_min)
		return FALSE;
	if ((conditions & LF_LOOT_COND_WEIGHT_MAX) != 0 && weight > rule->weight_max)
		return FALSE;
	if ((conditions & LF_LOOT_COND_PER_WEIGHT_MIN) != 0 &&
	    value_per_weight(value, weight) < rule->per_weight_min)
		return FALSE;
	if ((conditions & LF_LOOT_COND_PER_WEIGHT_MAX) != 0 &&
	    value_per_weight(value, weight) > rule->per_weight_max)
		return FALSE;

	/* --- what it is --- */
	if ((conditions & LF_LOOT_COND_KINDS) != 0 && (rule->kinds & (1u << (guint)kind)) == 0)
		return FALSE;
	if ((conditions & LF_LOOT_COND_SLOTS) != 0 &&
	    (!lf_loot_item_slot(item, &slot) || (rule->slots & (1u << (guint)slot)) == 0))
		return FALSE;
	if ((conditions & LF_LOOT_COND_MATERIALS) != 0) {
		material = lf_loot_item_material(item);
		found = FALSE;
		for (i = 0; material != NULL && rule->materials != NULL && i < rule->materials->len; i++)
			if (g_ascii_strcasecmp((const gchar *)g_ptr_array_index(rule->materials, i), material) == 0)
				found = TRUE;
		if (!found)
			return FALSE;
	}
	if ((conditions & LF_LOOT_COND_ARMOR_WEIGHTS) != 0 &&
	    (rule->armor_weights & (1u << (guint)lf_armor_weight_for_item(item))) == 0)
		return FALSE;
	if ((conditions & LF_LOOT_COND_ENCHANTED) != 0 &&
	    !tri_holds(rule->enchanted, lf_item_is_enchanted(item)))
		return FALSE;

	/* --- the name --- */
	if ((conditions & LF_LOOT_COND_TEXT) != 0 && rule->text != NULL) {
		name = lf_item_get_name(item);
		folded_name = g_utf8_casefold(name, -1);
		folded_text = g_utf8_casefold(rule->text, -1);
		if (strstr(folded_name, folded_text) == NULL)
			return FALSE;
	}

	/* --- the seams: the character, the collection --- */
	if ((conditions & LF_LOOT_COND_NEW_APPEARANCE) != 0 &&
	    !tri_holds(rule->new_appearance,
	               self->appearance.func != NULL && self->appearance.func(item, self->appearance.data)))
		return FALSE;
	if ((conditions & LF_LOOT_COND_USABLE) != 0 &&
	    !tri_holds(rule->usable, self->usable.func != NULL && self->usable.func(item, self->usable.data)))
		return FALSE;

	/* --- mods' predicates: every one must hold --- */
	if ((conditions & LF_LOOT_COND_PREDICATES) != 0 && rule->predicates != NULL) {
		for (i = 0; i < rule->predicates->len; i++)
			if (!custom_predicate(self, (const gchar *)g_ptr_array_index(rule->predicates, i), item,
			                      kind))
				return FALSE;
	}
	return TRUE;
}

/* fills a decision from a rule */
static void
decision_from_rule(
	LfLootDecision  *decision,
	const LfLootRule *rule,
	gint             index
){
	decision->action = rule->action;
	decision->rule_index = index;
	decision->rule_name = g_strdup(rule->name);
	decision->has_color = rule->has_color;
	decision->color[0] = rule->color[0];
	decision->color[1] = rule->color[1];
	decision->color[2] = rule->color[2];
	decision->sound = rule->sound;
}

LfLootDecision *
lf_loot_filter_evaluate(
	LfLootFilter *self,
	LfItem       *item
){
	LfLootDecision *decision;
	guint i;

	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), NULL);
	g_return_val_if_fail(LF_IS_ITEM(item), NULL);

	decision = g_new0(LfLootDecision, 1);
	decision->action = LF_LOOT_ACTION_SHOW;
	decision->rule_index = -1;
	decision->sound = -1;

	/* a switched-off filter is the classic game */
	if (!self->enabled)
		return decision;

	/* --- the first enabled rule that matches decides --- */
	decision->action = self->default_action;
	for (i = 0; i < self->rules->len; i++) {
		LfLootRule *rule;

		rule = (LfLootRule *)g_ptr_array_index(self->rules, i);
		if (!rule->enabled || !lf_loot_filter_rule_matches(self, rule, item))
			continue;
		decision_from_rule(decision, rule, (gint)i);
		break;
	}

	/* --- a mod may change the action --- */
	if (self->hooks != NULL &&
	    lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_LOOT_FILTER_DECIDE) > 0) {
		g_autoptr(LfHookEvent) event = NULL;
		const gchar *nick;
		gint value;

		event = lf_hook_event_new(LF_HOOK_LOOT_FILTER_DECIDE);
		fill_event(event, item, lf_loot_classify_item(item));
		lf_hook_event_set_string(event, "action",
		                         lf_enum_to_nick(LF_TYPE_LOOT_ACTION, (gint)decision->action));
		lf_hook_event_set_string(event, "rule", decision->rule_name != NULL ? decision->rule_name : "");
		lf_hook_event_set_int(event, "rule-index", decision->rule_index);
		lf_hook_bus_emit(self->hooks, event);
		nick = lf_hook_event_get_string(event, "action");
		if (nick != NULL && lf_enum_from_nick(LF_TYPE_LOOT_ACTION, nick, &value))
			decision->action = (LfLootAction)value;
		else if (nick != NULL)
			g_warning("loot filter: a handler set the unknown action \"%s\"", nick);
	}

	/* --- quest items and gold are never hidden or left behind --- */
	if ((decision->action == LF_LOOT_ACTION_HIDE || decision->action == LF_LOOT_ACTION_LEAVE) &&
	    lf_loot_item_is_protected(item)) {
		decision->action = LF_LOOT_ACTION_SHOW;
		decision->kept = TRUE;
	}
	return decision;
}

/* ------------------------------------------------------------------ */
/* YAML                                                                 */
/* ------------------------------------------------------------------ */

/* the scalar text of a node, NULL for mappings, sequences and null */
static const gchar *
scalar_of(YamlNode *node)
{
	if (node == NULL)
		return NULL;

	/* a plain null keeps its text too (a quoted "null" is a string since
	 * yaml-glib's fix at the M21 integration) */
	if (yaml_node_get_node_type(node) != YAML_NODE_SCALAR && yaml_node_get_node_type(node) != YAML_NODE_NULL)
		return NULL;
	return yaml_node_get_scalar(node);
}

/* a double-quoted string member (so "null" or "yes" stay strings) */
static void
set_quoted(
	YamlMapping *mapping,
	const gchar *key,
	const gchar *value
){
	g_autoptr(YamlNode) node = NULL;

	node = yaml_node_new_string(value);
	yaml_node_set_scalar_style(node, YAML_SCALAR_STYLE_DOUBLE_QUOTED);
	yaml_mapping_set_member(mapping, key, node);
}

/* a number: an integer when it is whole */
static void
set_number(
	YamlMapping *mapping,
	const gchar *key,
	gdouble      value
){
	if (value == floor(value) && fabs(value) < 1e15)
		yaml_mapping_set_int_member(mapping, key, (gint64)value);
	else
		yaml_mapping_set_double_member(mapping, key, value);
}

/* a sequence of the nicks of the bits set in @mask */
static YamlSequence *
mask_sequence(
	GType type,
	guint mask
){
	YamlSequence *list;
	const gchar *nick;
	gint i;

	list = yaml_sequence_new();
	for (i = 0; i < 32; i++) {
		if ((mask & (1u << i)) == 0)
			continue;
		nick = lf_enum_to_nick(type, i);
		if (nick != NULL)
			yaml_sequence_add_string_element(list, nick);
	}
	return list;
}

/* a sequence of strings */
static YamlSequence *
strings_sequence(GPtrArray *strings)
{
	YamlSequence *list;
	guint i;

	list = yaml_sequence_new();
	for (i = 0; strings != NULL && i < strings->len; i++) {
		g_autoptr(YamlNode) node = NULL;

		node = yaml_node_new_string((const gchar *)g_ptr_array_index(strings, i));
		yaml_node_set_scalar_style(node, YAML_SCALAR_STYLE_DOUBLE_QUOTED);
		yaml_sequence_add_element(list, node);
	}
	return list;
}

/* the colour as "#rrggbb" */
static gchar *
color_text(const gfloat *color)
{
	return g_strdup_printf("#%02x%02x%02x", (guint)(color[0] * 255.0f + 0.5f),
	                       (guint)(color[1] * 255.0f + 0.5f), (guint)(color[2] * 255.0f + 0.5f));
}

static YamlMapping *
lf_loot_rule_to_mapping(const LfLootRule *rule)
{
	YamlMapping *entry;
	YamlMapping *when;
	guint c;

	entry = yaml_mapping_new();
	set_quoted(entry, "name", rule->name);
	yaml_mapping_set_boolean_member(entry, "enabled", rule->enabled);
	yaml_mapping_set_string_member(entry, "action",
	                               lf_enum_to_nick(LF_TYPE_LOOT_ACTION, (gint)rule->action));
	if (rule->has_color) {
		g_autofree gchar *color = color_text(rule->color);

		set_quoted(entry, "color", color);
	}
	if (rule->sound >= 0)
		yaml_mapping_set_int_member(entry, "sound", rule->sound);

	/* the conditions in a fixed order, so profiles diff well */
	when = yaml_mapping_new();
	c = rule->conditions;
	if ((c & LF_LOOT_COND_TIER_MIN) != 0)
		yaml_mapping_set_string_member(when, "tier-min",
		                               lf_enum_to_nick(LF_TYPE_ITEM_TIER, rule->tier_min));
	if ((c & LF_LOOT_COND_TIER_MAX) != 0)
		yaml_mapping_set_string_member(when, "tier-max",
		                               lf_enum_to_nick(LF_TYPE_ITEM_TIER, rule->tier_max));
	if ((c & LF_LOOT_COND_VALUE_MIN) != 0)
		set_number(when, "value-min", rule->value_min);
	if ((c & LF_LOOT_COND_VALUE_MAX) != 0)
		set_number(when, "value-max", rule->value_max);
	if ((c & LF_LOOT_COND_WEIGHT_MIN) != 0)
		set_number(when, "weight-min", rule->weight_min);
	if ((c & LF_LOOT_COND_WEIGHT_MAX) != 0)
		set_number(when, "weight-max", rule->weight_max);
	if ((c & LF_LOOT_COND_PER_WEIGHT_MIN) != 0)
		set_number(when, "value-per-weight-min", rule->per_weight_min);
	if ((c & LF_LOOT_COND_PER_WEIGHT_MAX) != 0)
		set_number(when, "value-per-weight-max", rule->per_weight_max);
	if ((c & LF_LOOT_COND_KINDS) != 0) {
		g_autoptr(YamlSequence) list = mask_sequence(LF_TYPE_LOOT_KIND, rule->kinds);

		yaml_mapping_set_sequence_member(when, "kinds", list);
	}
	if ((c & LF_LOOT_COND_SLOTS) != 0) {
		g_autoptr(YamlSequence) list = mask_sequence(LF_TYPE_LOOT_SLOT, rule->slots);

		yaml_mapping_set_sequence_member(when, "slots", list);
	}
	if ((c & LF_LOOT_COND_MATERIALS) != 0) {
		g_autoptr(YamlSequence) list = strings_sequence(rule->materials);

		yaml_mapping_set_sequence_member(when, "materials", list);
	}
	if ((c & LF_LOOT_COND_ARMOR_WEIGHTS) != 0) {
		g_autoptr(YamlSequence) list = mask_sequence(LF_TYPE_ARMOR_WEIGHT, rule->armor_weights);

		yaml_mapping_set_sequence_member(when, "armor-weights", list);
	}
	if ((c & LF_LOOT_COND_ENCHANTED) != 0)
		yaml_mapping_set_boolean_member(when, "enchanted", rule->enchanted == LF_LOOT_TRI_YES);
	if ((c & LF_LOOT_COND_TEXT) != 0 && rule->text != NULL)
		set_quoted(when, "text", rule->text);
	if ((c & LF_LOOT_COND_NEW_APPEARANCE) != 0)
		yaml_mapping_set_boolean_member(when, "new-appearance", rule->new_appearance == LF_LOOT_TRI_YES);
	if ((c & LF_LOOT_COND_USABLE) != 0)
		yaml_mapping_set_boolean_member(when, "usable", rule->usable == LF_LOOT_TRI_YES);
	if ((c & LF_LOOT_COND_PREDICATES) != 0) {
		g_autoptr(YamlSequence) list = strings_sequence(rule->predicates);

		yaml_mapping_set_sequence_member(when, "predicates", list);
	}
	yaml_mapping_set_mapping_member(entry, "when", when);
	yaml_mapping_unref(when);
	return entry;
}

/* serializes a root mapping */
static gchar *
mapping_to_text(YamlMapping *root)
{
	g_autoptr(YamlNode) node = NULL;
	g_autoptr(YamlGenerator) generator = NULL;

	node = yaml_node_new_mapping(root);
	generator = yaml_generator_new();
	yaml_generator_set_root(generator, node);
	return yaml_generator_to_data(generator, NULL, NULL);
}

gchar *
lf_loot_rule_to_yaml(const LfLootRule *self)
{
	g_autoptr(YamlMapping) entry = NULL;

	g_return_val_if_fail(self != NULL, NULL);

	entry = lf_loot_rule_to_mapping(self);
	return mapping_to_text(entry);
}

gchar *
lf_loot_filter_to_yaml(LfLootFilter *self)
{
	g_autoptr(YamlMapping) root = NULL;
	g_autoptr(YamlSequence) list = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), NULL);

	root = yaml_mapping_new();
	yaml_mapping_set_int_member(root, "version", LF_LOOT_FILTER_VERSION);
	set_quoted(root, "name", self->name);
	yaml_mapping_set_string_member(root, "default",
	                               lf_enum_to_nick(LF_TYPE_LOOT_ACTION, (gint)self->default_action));
	list = yaml_sequence_new();
	for (i = 0; i < self->rules->len; i++) {
		g_autoptr(YamlMapping) entry = NULL;

		entry = lf_loot_rule_to_mapping((LfLootRule *)g_ptr_array_index(self->rules, i));
		yaml_sequence_add_mapping_element(list, entry);
	}
	yaml_mapping_set_sequence_member(root, "rules", list);
	return mapping_to_text(root);
}

/* --- reading --- */

/* a number scalar, FALSE when the text is not a finite number */
static gboolean
number_of(
	YamlNode *node,
	gdouble  *out
){
	const gchar *text;
	gchar *end;
	gdouble value;

	text = scalar_of(node);
	if (text == NULL || text[0] == '\0')
		return FALSE;
	value = g_ascii_strtod(text, &end);
	if (*end != '\0' || !isfinite(value))
		return FALSE;
	*out = value;
	return TRUE;
}

/* true / false (also yes / no, on / off) */
static gboolean
boolean_of(
	YamlNode *node,
	gboolean *out
){
	const gchar *text;

	text = scalar_of(node);
	if (text == NULL)
		return FALSE;
	if (g_ascii_strcasecmp(text, "true") == 0 || g_ascii_strcasecmp(text, "yes") == 0 ||
	    g_ascii_strcasecmp(text, "on") == 0) {
		*out = TRUE;
		return TRUE;
	}
	if (g_ascii_strcasecmp(text, "false") == 0 || g_ascii_strcasecmp(text, "no") == 0 ||
	    g_ascii_strcasecmp(text, "off") == 0) {
		*out = FALSE;
		return TRUE;
	}
	return FALSE;
}

/* "#rrggbb" or "rrggbb" */
static gboolean
color_of(
	const gchar *text,
	gfloat      *out
){
	guint64 value;
	gchar *end;

	if (text == NULL)
		return FALSE;
	if (text[0] == '#')
		text++;
	if (strlen(text) != 6)
		return FALSE;
	value = g_ascii_strtoull(text, &end, 16);
	if (*end != '\0')
		return FALSE;
	out[0] = (gfloat)((value >> 16) & 0xff) / 255.0f;
	out[1] = (gfloat)((value >> 8) & 0xff) / 255.0f;
	out[2] = (gfloat)(value & 0xff) / 255.0f;
	return TRUE;
}

/* a list of nicks (a sequence or one scalar) as a bit mask of @type */
static gboolean
mask_of(
	YamlNode *node,
	GType     type,
	guint    *out
){
	YamlSequence *list;
	const gchar *text;
	guint mask;
	guint i;
	gint value;

	mask = 0;
	if (yaml_node_get_node_type(node) == YAML_NODE_SEQUENCE) {
		list = yaml_node_get_sequence(node);
		for (i = 0; i < yaml_sequence_get_length(list); i++) {
			text = scalar_of(yaml_sequence_get_element(list, i));
			if (text == NULL || !lf_enum_from_nick(type, text, &value) || value < 0 || value > 31)
				return FALSE;
			mask |= 1u << value;
		}
	} else {
		text = scalar_of(node);
		if (text == NULL || !lf_enum_from_nick(type, text, &value) || value < 0 || value > 31)
			return FALSE;
		mask = 1u << value;
	}
	*out = mask;
	return mask != 0;
}

/* a list of strings (a sequence or one scalar) */
static GPtrArray *
strings_of(YamlNode *node)
{
	GPtrArray *strings;
	YamlSequence *list;
	const gchar *text;
	guint i;

	strings = g_ptr_array_new_with_free_func(g_free);
	if (yaml_node_get_node_type(node) == YAML_NODE_SEQUENCE) {
		list = yaml_node_get_sequence(node);
		for (i = 0; i < yaml_sequence_get_length(list); i++) {
			text = scalar_of(yaml_sequence_get_element(list, i));
			if (text == NULL || text[0] == '\0') {
				g_ptr_array_unref(strings);
				return NULL;
			}
			g_ptr_array_add(strings, g_strdup(text));
		}
	} else {
		text = scalar_of(node);
		if (text == NULL || text[0] == '\0') {
			g_ptr_array_unref(strings);
			return NULL;
		}
		g_ptr_array_add(strings, g_strdup(text));
	}
	if (strings->len == 0) {
		g_ptr_array_unref(strings);
		return NULL;
	}
	return strings;
}

/* the numeric bounds: YAML key, condition bit, field */
static const struct {
	const gchar *key;
	guint        bit;
	gsize        offset;
} ranges[] = {
	{ "value-min", LF_LOOT_COND_VALUE_MIN, G_STRUCT_OFFSET(LfLootRule, value_min) },
	{ "value-max", LF_LOOT_COND_VALUE_MAX, G_STRUCT_OFFSET(LfLootRule, value_max) },
	{ "weight-min", LF_LOOT_COND_WEIGHT_MIN, G_STRUCT_OFFSET(LfLootRule, weight_min) },
	{ "weight-max", LF_LOOT_COND_WEIGHT_MAX, G_STRUCT_OFFSET(LfLootRule, weight_max) },
	{ "value-per-weight-min", LF_LOOT_COND_PER_WEIGHT_MIN, G_STRUCT_OFFSET(LfLootRule, per_weight_min) },
	{ "value-per-weight-max", LF_LOOT_COND_PER_WEIGHT_MAX, G_STRUCT_OFFSET(LfLootRule, per_weight_max) }
};

/* one condition of a rule's "when"; FALSE with @error set */
static gboolean
read_condition(
	LfLootRule   *rule,
	const gchar  *key,
	YamlNode     *node,
	GError      **error
){
	g_autoptr(GPtrArray) strings = NULL;
	gdouble number;
	gboolean flag;
	guint mask;
	guint i;
	LfItemTier tier;
	const gchar *text;

	if (g_strcmp0(key, "tier-min") == 0 || g_strcmp0(key, "tier-max") == 0) {
		text = scalar_of(node);
		if (text == NULL || !lf_item_tier_from_nick(text, &tier)) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "\"%s\" is not a tier (poor .. artifact)",
			            text != NULL ? text : "?");
			return FALSE;
		}
		if (g_str_has_suffix(key, "-min")) {
			rule->tier_min = (gint)tier;
			rule->conditions |= LF_LOOT_COND_TIER_MIN;
		} else {
			rule->tier_max = (gint)tier;
			rule->conditions |= LF_LOOT_COND_TIER_MAX;
		}
		return TRUE;
	}

	/* --- the numeric bounds --- */
	for (i = 0; i < G_N_ELEMENTS(ranges); i++) {
		if (g_strcmp0(key, ranges[i].key) != 0)
			continue;
		if (!number_of(node, &number) || number < 0.0) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "\"%s\" needs a number of at least 0", key);
			return FALSE;
		}
		G_STRUCT_MEMBER(gdouble, rule, ranges[i].offset) = number;
		rule->conditions |= ranges[i].bit;
		return TRUE;
	}
	if (g_strcmp0(key, "kinds") == 0) {
		if (!mask_of(node, LF_TYPE_LOOT_KIND, &mask)) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "\"kinds\" needs item kinds (weapon, armor, ...)");
			return FALSE;
		}
		lf_loot_rule_set_kinds(rule, mask);
		return TRUE;
	}
	if (g_strcmp0(key, "slots") == 0) {
		if (!mask_of(node, LF_TYPE_LOOT_SLOT, &mask)) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "\"slots\" needs equipment slots (head, ring, ...)");
			return FALSE;
		}
		lf_loot_rule_set_slots(rule, mask);
		return TRUE;
	}
	if (g_strcmp0(key, "armor-weights") == 0) {
		if (!mask_of(node, LF_TYPE_ARMOR_WEIGHT, &mask)) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
			            "\"armor-weights\" needs leather, chain or plate");
			return FALSE;
		}
		lf_loot_rule_set_armor_weights(rule, mask);
		return TRUE;
	}
	if (g_strcmp0(key, "materials") == 0 || g_strcmp0(key, "predicates") == 0) {
		strings = strings_of(node);
		if (strings == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "\"%s\" needs a list of names", key);
			return FALSE;
		}
		g_ptr_array_add(strings, NULL);
		if (key[0] == 'm')
			lf_loot_rule_set_materials(rule, (const gchar *const *)strings->pdata);
		else
			lf_loot_rule_set_predicates(rule, (const gchar *const *)strings->pdata);
		return TRUE;
	}
	if (g_strcmp0(key, "enchanted") == 0 || g_strcmp0(key, "new-appearance") == 0 ||
	    g_strcmp0(key, "usable") == 0) {
		if (!boolean_of(node, &flag)) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "\"%s\" needs true or false", key);
			return FALSE;
		}
		if (key[0] == 'e')
			lf_loot_rule_set_enchanted(rule, flag ? LF_LOOT_TRI_YES : LF_LOOT_TRI_NO);
		else if (key[0] == 'n')
			lf_loot_rule_set_new_appearance(rule, flag ? LF_LOOT_TRI_YES : LF_LOOT_TRI_NO);
		else
			lf_loot_rule_set_usable(rule, flag ? LF_LOOT_TRI_YES : LF_LOOT_TRI_NO);
		return TRUE;
	}
	if (g_strcmp0(key, "text") == 0) {
		text = scalar_of(node);
		if (text == NULL || text[0] == '\0') {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "\"text\" needs some text");
			return FALSE;
		}
		lf_loot_rule_set_text(rule, text);
		return TRUE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "unknown condition \"%s\"", key);
	return FALSE;
}

static LfLootRule *
lf_loot_rule_new_from_mapping(
	YamlMapping  *entry,
	GError      **error
){
	g_autoptr(LfLootRule) rule = NULL;
	YamlMapping *when;
	YamlNode *node;
	const gchar *text;
	GList *members;
	GList *link;
	gboolean flag;
	gdouble number;
	gint value;

	/* --- the rule's own keys --- */
	rule = lf_loot_rule_new("", LF_LOOT_ACTION_SHOW);
	members = yaml_mapping_get_members(entry);
	for (link = members; link != NULL; link = link->next) {
		const gchar *key;

		key = (const gchar *)link->data;
		node = yaml_mapping_get_member(entry, key);
		if (g_strcmp0(key, "name") == 0) {
			text = scalar_of(node);
			if (text == NULL) {
				g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "\"name\" needs text");
				g_list_free(members);
				return NULL;
			}
			g_free(rule->name);
			rule->name = g_strdup(text);
		} else if (g_strcmp0(key, "enabled") == 0) {
			if (!boolean_of(node, &flag)) {
				g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "\"enabled\" needs true or false");
				g_list_free(members);
				return NULL;
			}
			rule->enabled = flag;
		} else if (g_strcmp0(key, "action") == 0) {
			text = scalar_of(node);
			if (text == NULL || !lf_enum_from_nick(LF_TYPE_LOOT_ACTION, text, &value)) {
				g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
				            "\"%s\" is not an action (take, show, hide, leave)", text != NULL ? text : "?");
				g_list_free(members);
				return NULL;
			}
			rule->action = (LfLootAction)value;
		} else if (g_strcmp0(key, "color") == 0) {
			if (!color_of(scalar_of(node), rule->color)) {
				g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "\"color\" needs \"#rrggbb\"");
				g_list_free(members);
				return NULL;
			}
			rule->has_color = TRUE;
		} else if (g_strcmp0(key, "sound") == 0) {
			if (!number_of(node, &number) || number < 0.0 || number > 100000.0) {
				g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "\"sound\" needs a clip number");
				g_list_free(members);
				return NULL;
			}
			rule->sound = (gint)number;
		} else if (g_strcmp0(key, "when") != 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "unknown key \"%s\"", key);
			g_list_free(members);
			return NULL;
		}
	}
	g_list_free(members);

	/* --- the conditions --- */
	node = yaml_mapping_get_member(entry, "when");
	if (node != NULL && yaml_node_get_node_type(node) != YAML_NODE_NULL) {
		if (yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "\"when\" must be a mapping");
			return NULL;
		}
		when = yaml_node_get_mapping(node);
		members = yaml_mapping_get_members(when);
		for (link = members; link != NULL; link = link->next) {
			const gchar *key;

			key = (const gchar *)link->data;
			if (!read_condition(rule, key, yaml_mapping_get_member(when, key), error)) {
				g_list_free(members);
				return NULL;
			}
		}
		g_list_free(members);
	}
	return (LfLootRule *)g_steal_pointer(&rule);
}

/* parses text into a root node; FALSE with @error set */
static YamlNode *
parse_root(
	const gchar  *yaml,
	gssize        length,
	GError      **error
){
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GError) local = NULL;
	YamlNode *node;

	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, yaml, length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "bad YAML: %s", local->message);
		return NULL;
	}
	node = yaml_parser_get_root(parser);
	if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "bad YAML: expected a mapping");
		return NULL;
	}
	return yaml_node_ref(node);
}

LfLootRule *
lf_loot_rule_new_from_yaml(
	const gchar  *yaml,
	GError      **error
){
	g_autoptr(YamlNode) root = NULL;

	g_return_val_if_fail(yaml != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	root = parse_root(yaml, -1, error);
	if (root == NULL)
		return NULL;
	return lf_loot_rule_new_from_mapping(yaml_node_get_mapping(root), error);
}

gint
lf_loot_filter_add_rule_from_yaml(
	LfLootFilter  *self,
	const gchar   *yaml,
	GError       **error
){
	g_autoptr(LfLootRule) rule = NULL;
	gint existing;

	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), -1);
	g_return_val_if_fail(yaml != NULL, -1);
	g_return_val_if_fail(error == NULL || *error == NULL, -1);

	rule = lf_loot_rule_new_from_yaml(yaml, error);
	if (rule == NULL)
		return -1;

	/* a mod's setup may run twice: the same name replaces in place */
	existing = rule->name[0] != '\0' ? lf_loot_filter_find_rule(self, rule->name) : -1;
	if (existing >= 0) {
		g_ptr_array_remove_index(self->rules, (guint)existing);
		g_ptr_array_insert(self->rules, existing, lf_loot_rule_ref(rule));
		changed(self);
		return existing;
	}
	return (gint)lf_loot_filter_add_rule(self, rule);
}

gboolean
lf_loot_filter_load_yaml(
	LfLootFilter  *self,
	const gchar   *yaml,
	gssize         length,
	GError       **error
){
	g_autoptr(YamlNode) root_node = NULL;
	g_autoptr(GPtrArray) rules = NULL;
	g_autofree gchar *name = NULL;
	YamlMapping *root;
	YamlNode *node;
	YamlSequence *list;
	const gchar *text;
	gdouble number;
	gint value;
	guint i;
	LfLootAction default_action;

	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), FALSE);
	g_return_val_if_fail(yaml != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- stage everything first: bad input changes nothing --- */
	root_node = parse_root(yaml, length, error);
	if (root_node == NULL)
		return FALSE;
	root = yaml_node_get_mapping(root_node);
	node = yaml_mapping_get_member(root, "version");
	if (node != NULL) {
		if (!number_of(node, &number) || number < 1.0 || number > (gdouble)LF_LOOT_FILTER_VERSION) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
			            "unsupported loot filter version (this build reads version %d)",
			            LF_LOOT_FILTER_VERSION);
			return FALSE;
		}
	}
	text = scalar_of(yaml_mapping_get_member(root, "name"));
	name = g_strdup(text != NULL && text[0] != '\0' ? text : "custom");
	default_action = LF_LOOT_ACTION_SHOW;
	node = yaml_mapping_get_member(root, "default");
	if (node != NULL) {
		text = scalar_of(node);
		if (text == NULL || !lf_enum_from_nick(LF_TYPE_LOOT_ACTION, text, &value)) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
			            "\"default\" is not an action (take, show, hide, leave)");
			return FALSE;
		}
		default_action = (LfLootAction)value;
	}
	rules = g_ptr_array_new_with_free_func((GDestroyNotify)lf_loot_rule_unref);
	node = yaml_mapping_get_member(root, "rules");
	if (node != NULL && yaml_node_get_node_type(node) != YAML_NODE_NULL) {
		if (yaml_node_get_node_type(node) != YAML_NODE_SEQUENCE) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "\"rules\" must be a list");
			return FALSE;
		}
		list = yaml_node_get_sequence(node);
		for (i = 0; i < yaml_sequence_get_length(list); i++) {
			g_autoptr(GError) local = NULL;
			LfLootRule *rule;
			YamlNode *element;

			element = yaml_sequence_get_element(list, i);
			if (element == NULL || yaml_node_get_node_type(element) != YAML_NODE_MAPPING) {
				g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "rule %u is not a mapping", i + 1);
				return FALSE;
			}
			rule = lf_loot_rule_new_from_mapping(yaml_node_get_mapping(element), &local);
			if (rule == NULL) {
				g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "rule %u: %s", i + 1, local->message);
				return FALSE;
			}
			g_ptr_array_add(rules, rule);
		}
	}

	/* --- apply --- */
	g_free(self->name);
	self->name = g_steal_pointer(&name);
	self->default_action = default_action;
	g_ptr_array_unref(self->rules);
	self->rules = (GPtrArray *)g_steal_pointer(&rules);
	g_object_notify_by_pspec(G_OBJECT(self), properties[PROP_NAME]);
	g_object_notify_by_pspec(G_OBJECT(self), properties[PROP_DEFAULT_ACTION]);
	changed(self);
	return TRUE;
}

gboolean
lf_loot_filter_load_file(
	LfLootFilter  *self,
	const gchar   *path,
	GError       **error
){
	g_autofree gchar *data = NULL;
	g_autoptr(GError) local = NULL;
	gsize length;

	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), FALSE);
	g_return_val_if_fail(path != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_file_get_contents(path, &data, &length, &local)) {
		g_set_error(error, LF_ERROR, g_error_matches(local, G_FILE_ERROR, G_FILE_ERROR_NOENT)
		            ? LF_ERROR_NOT_FOUND : LF_ERROR_IO, "cannot read %s: %s", path, local->message);
		return FALSE;
	}
	if (!lf_loot_filter_load_yaml(self, data, (gssize)length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: %s", path, local->message);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_loot_filter_save_file(
	LfLootFilter  *self,
	const gchar   *path,
	GError       **error
){
	g_autofree gchar *data = NULL;
	g_autofree gchar *dir = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), FALSE);
	g_return_val_if_fail(path != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	data = lf_loot_filter_to_yaml(self);
	if (data == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "cannot write the loot filter as YAML");
		return FALSE;
	}
	dir = g_path_get_dirname(path);
	if (g_mkdir_with_parents(dir, 0700) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot create %s", dir);
		return FALSE;
	}
	if (!g_file_set_contents(path, data, -1, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot write %s: %s", path, local->message);
		return FALSE;
	}
	return TRUE;
}
