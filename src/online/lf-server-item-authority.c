/*
 * lf-server-item-authority.c - the item authority interface, market
 * items and the default structural rules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.1.  See lf-server-item-authority.h and
 * docs/online/market.org ("Items on the server").
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* sane bounds for a client's item state: Daggerfall's own stay far below */
#define MAX_TEMPLATE      (4096)
#define MAX_GROUP_INDEX   (1024)
#define MAX_CONDITION     (100000)
#define MAX_STACK         (10000)
#define MAX_VALUE         (G_GINT64_CONSTANT(100000000))
#define MAX_WEIGHT        (1000.0)
#define MAX_ENCHANTMENTS  (32)
#define MAX_NAME          (64)

/* ------------------------------------------------------------------ */
/* LfMarketItem                                                       */

struct _LfMarketItem {
	gint        ref_count;
	gchar      *id;
	GVariant   *state;
	gchar      *name;
	gint        group;
	gint        group_index;
	LfItemTier  tier;
	gchar      *slot;
	gint64      value;
	gchar      *kind;
};

G_DEFINE_BOXED_TYPE(LfMarketItem, lf_market_item, lf_market_item_ref, lf_market_item_unref)

LfMarketItem *
lf_market_item_new(
	GVariant    *state,
	const gchar *name,
	gint         group,
	gint         group_index,
	LfItemTier   tier,
	const gchar *slot,
	gint64       value
){
	LfMarketItem *self;

	g_return_val_if_fail(state != NULL, NULL);

	self = g_new0(LfMarketItem, 1);
	self->ref_count = 1;
	self->state = g_variant_ref_sink(state);
	self->name = g_strdup(name != NULL ? name : "");
	self->group = group;
	self->group_index = group_index;
	self->tier = tier;
	self->slot = g_strdup(slot != NULL ? slot : "none");
	self->value = value;
	self->kind = g_strdup_printf("%d:%d", group, group_index);
	return self;
}

LfMarketItem *
lf_market_item_new_from_variant(
	GVariant  *record,
	GError   **error
){
	g_autoptr(GVariant) state = NULL;
	const gchar *id;
	const gchar *name;
	const gchar *tier_nick;
	const gchar *slot;
	gint32 group;
	gint32 group_index;
	gint64 value;
	LfItemTier tier;
	LfMarketItem *self;

	if (record == NULL || !g_variant_is_of_type(record, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(record, "id", "&s", &id) ||
	    !g_variant_lookup(record, "name", "&s", &name) ||
	    !g_variant_lookup(record, "group", "i", &group) ||
	    !g_variant_lookup(record, "group-index", "i", &group_index) ||
	    !g_variant_lookup(record, "tier", "&s", &tier_nick) ||
	    !g_variant_lookup(record, "slot", "&s", &slot) ||
	    !g_variant_lookup(record, "value", "x", &value) ||
	    !lf_item_tier_from_nick(tier_nick, &tier)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "market item: a field is missing");
		return NULL;
	}
	state = g_variant_lookup_value(record, "state", G_VARIANT_TYPE_VARDICT);
	if (state == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "market item: no item state");
		return NULL;
	}
	self = lf_market_item_new(state, name, group, group_index, tier, slot, value);
	if (id[0] != '\0')
		self->id = g_strdup(id);
	return self;
}

LfMarketItem *
lf_market_item_ref(LfMarketItem *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_market_item_unref(LfMarketItem *self)
{
	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->id);
	g_variant_unref(self->state);
	g_free(self->name);
	g_free(self->slot);
	g_free(self->kind);
	g_free(self);
}

GVariant *
lf_market_item_to_variant(LfMarketItem *self)
{
	GVariantDict dict;

	g_return_val_if_fail(self != NULL, NULL);

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "id", "s", self->id != NULL ? self->id : "");
	g_variant_dict_insert_value(&dict, "state", self->state);
	g_variant_dict_insert(&dict, "name", "s", self->name);
	g_variant_dict_insert(&dict, "group", "i", (gint32)self->group);
	g_variant_dict_insert(&dict, "group-index", "i", (gint32)self->group_index);
	g_variant_dict_insert(&dict, "tier", "s", lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)self->tier));
	g_variant_dict_insert(&dict, "slot", "s", self->slot);
	g_variant_dict_insert(&dict, "value", "x", self->value);
	g_variant_dict_insert(&dict, "kind", "s", self->kind);
	return g_variant_dict_end(&dict);
}

const gchar *
lf_market_item_get_id(LfMarketItem *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->id;
}

void
lf_market_item_set_id(
	LfMarketItem *self,
	const gchar  *id
){
	g_return_if_fail(self != NULL);
	g_return_if_fail(self->id == NULL);
	g_return_if_fail(lf_online_account_is_valid(id));
	self->id = g_strdup(id);
}

GVariant *
lf_market_item_get_state(LfMarketItem *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->state;
}

const gchar *
lf_market_item_get_name(LfMarketItem *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->name;
}

gint
lf_market_item_get_group(LfMarketItem *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->group;
}

gint
lf_market_item_get_group_index(LfMarketItem *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->group_index;
}

LfItemTier
lf_market_item_get_tier(LfMarketItem *self)
{
	g_return_val_if_fail(self != NULL, LF_ITEM_TIER_NONE);
	return self->tier;
}

const gchar *
lf_market_item_get_slot(LfMarketItem *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->slot;
}

gint64
lf_market_item_get_value(LfMarketItem *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->value;
}

const gchar *
lf_market_item_get_kind(LfMarketItem *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->kind;
}

guint
lf_market_item_get_units(LfMarketItem *self)
{
	gint32 stack;

	g_return_val_if_fail(self != NULL, 1);
	if (!g_variant_lookup(self->state, "stack", "i", &stack) || stack < 1)
		return 1;
	return (guint)stack;
}

LfMarketItem *
lf_market_item_new_part(
	LfMarketItem *self,
	guint         units
){
	GVariantDict state;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(units >= 1 && units <= (guint)G_MAXINT32, NULL);

	g_variant_dict_init(&state, self->state);
	g_variant_dict_insert(&state, "stack", "i", (gint32)units);
	return lf_market_item_new(g_variant_dict_end(&state), self->name, self->group, self->group_index,
	                          self->tier, self->slot, self->value);
}

/* ------------------------------------------------------------------ */
/* LfServerItemAuthority                                              */

G_DEFINE_INTERFACE(LfServerItemAuthority, lf_server_item_authority, G_TYPE_OBJECT)

static void
lf_server_item_authority_default_init(LfServerItemAuthorityInterface *iface)
{
	(void)iface;
}

LfMarketItem *
lf_server_item_authority_claim_item(
	LfServerItemAuthority  *self,
	const gchar            *account,
	GVariant               *state,
	const gchar            *name,
	const gchar            *slot,
	GError                **error
){
	LfServerItemAuthorityInterface *iface;

	g_return_val_if_fail(LF_IS_SERVER_ITEM_AUTHORITY(self), NULL);
	g_return_val_if_fail(account != NULL && state != NULL, NULL);

	iface = LF_SERVER_ITEM_AUTHORITY_GET_IFACE(self);
	if (iface->claim_item == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "item authority: claims unsupported");
		return NULL;
	}
	return iface->claim_item(self, account, state, name, slot, error);
}

gboolean
lf_server_item_authority_claim_gold(
	LfServerItemAuthority  *self,
	const gchar            *account,
	gint64                  coins,
	GError                **error
){
	LfServerItemAuthorityInterface *iface;

	g_return_val_if_fail(LF_IS_SERVER_ITEM_AUTHORITY(self), FALSE);
	g_return_val_if_fail(account != NULL, FALSE);

	iface = LF_SERVER_ITEM_AUTHORITY_GET_IFACE(self);
	if (iface->claim_gold == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "item authority: gold unsupported");
		return FALSE;
	}
	return iface->claim_gold(self, account, coins, error);
}

void
lf_server_item_authority_release_item(
	LfServerItemAuthority *self,
	const gchar           *account,
	LfMarketItem          *item
){
	LfServerItemAuthorityInterface *iface;

	g_return_if_fail(LF_IS_SERVER_ITEM_AUTHORITY(self));
	g_return_if_fail(account != NULL && item != NULL);

	iface = LF_SERVER_ITEM_AUTHORITY_GET_IFACE(self);
	if (iface->release_item != NULL)
		iface->release_item(self, account, item);
}

void
lf_server_item_authority_release_gold(
	LfServerItemAuthority *self,
	const gchar           *account,
	gint64                 coins
){
	LfServerItemAuthorityInterface *iface;

	g_return_if_fail(LF_IS_SERVER_ITEM_AUTHORITY(self));
	g_return_if_fail(account != NULL);

	iface = LF_SERVER_ITEM_AUTHORITY_GET_IFACE(self);
	if (iface->release_gold != NULL)
		iface->release_gold(self, account, coins);
}

gboolean
lf_server_item_authority_claim_materials(
	LfServerItemAuthority  *self,
	const gchar            *account,
	const gchar            *material,
	LfItemTier              tier,
	gint64                  count,
	GError                **error
){
	LfServerItemAuthorityInterface *iface;

	g_return_val_if_fail(LF_IS_SERVER_ITEM_AUTHORITY(self), FALSE);
	g_return_val_if_fail(account != NULL && material != NULL, FALSE);

	iface = LF_SERVER_ITEM_AUTHORITY_GET_IFACE(self);
	if (iface->claim_materials == NULL)
		return TRUE;
	return iface->claim_materials(self, account, material, tier, count, error);
}

void
lf_server_item_authority_release_materials(
	LfServerItemAuthority *self,
	const gchar           *account,
	const gchar           *material,
	LfItemTier             tier,
	gint64                 count
){
	LfServerItemAuthorityInterface *iface;

	g_return_if_fail(LF_IS_SERVER_ITEM_AUTHORITY(self));
	g_return_if_fail(account != NULL && material != NULL);

	iface = LF_SERVER_ITEM_AUTHORITY_GET_IFACE(self);
	if (iface->release_materials != NULL)
		iface->release_materials(self, account, material, tier, count);
}

/* ------------------------------------------------------------------ */
/* LfServerItemRules                                                  */

struct _LfServerItemRules {
	GObject              parent_instance;
	LfItemTemplateTable *templates;   /* nullable */
	gint64               max_gold;
};

static void lf_server_item_rules_authority_init(LfServerItemAuthorityInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfServerItemRules, lf_server_item_rules, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_SERVER_ITEM_AUTHORITY, lf_server_item_rules_authority_init))

static gboolean
bad_item(
	GError      **error,
	const gchar  *what
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "item: %s", what);
	return FALSE;
}

/* an int32 field inside [low, high] */
static gboolean
int_field(
	GVariant    *state,
	const gchar *key,
	gint32       low,
	gint32       high,
	gint32      *out
){
	gint32 value;

	if (!g_variant_lookup(state, key, "i", &value) || value < low || value > high)
		return FALSE;
	if (out != NULL)
		*out = value;
	return TRUE;
}

/* UTF-8, short, no control characters */
static gboolean
name_ok(const gchar *name)
{
	const gchar *p;

	if (name == NULL || name[0] == '\0' || strlen(name) > MAX_NAME ||
	    !g_utf8_validate(name, -1, NULL))
		return FALSE;
	for (p = name; *p != '\0'; p = g_utf8_next_char(p)) {
		if (g_unichar_iscntrl(g_utf8_get_char(p)))
			return FALSE;
	}
	return TRUE;
}

gboolean
lf_server_item_rules_check_state(
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) enchantments = NULL;
	g_autoptr(GVariant) magic = NULL;
	g_autoptr(GVariant) gear = NULL;
	guint64 uid;
	gint32 group;
	gint32 condition;
	gint32 max_condition;
	gint32 value;
	gdouble weight;

	if (state == NULL || !g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT))
		return bad_item(error, "not an item state");

	/* every field lf_item_new_from_state() reads, typed and bounded */
	if (!g_variant_lookup(state, "uid", "t", &uid) || uid == 0)
		return bad_item(error, "no uid");
	if (!int_field(state, "template", 0, MAX_TEMPLATE - 1, NULL) ||
	    !int_field(state, "group", 0, LF_ITEM_GROUP_CURRENCY, &group) ||
	    !int_field(state, "group-index", 0, MAX_GROUP_INDEX - 1, NULL) ||
	    !int_field(state, "material", -1, 4096, NULL) ||
	    !int_field(state, "max-condition", 0, MAX_CONDITION, &max_condition) ||
	    !int_field(state, "condition", 0, MAX_CONDITION, &condition) ||
	    !int_field(state, "stack", 1, MAX_STACK, NULL) ||
	    !int_field(state, "dye", G_MININT32, G_MAXINT32, NULL) ||
	    !int_field(state, "variant", G_MININT32, G_MAXINT32, NULL) ||
	    !int_field(state, "message", G_MININT32, G_MAXINT32, NULL) ||
	    !int_field(state, "value", 0, (gint32)MIN(MAX_VALUE, G_MAXINT32), &value) ||
	    !int_field(state, "archive", G_MININT32, G_MAXINT32, NULL) ||
	    !int_field(state, "record", G_MININT32, G_MAXINT32, NULL))
		return bad_item(error, "a field is missing or out of range");
	if (condition > max_condition)
		return bad_item(error, "condition above its maximum");
	if (!g_variant_lookup(state, "weight", "d", &weight) || !isfinite(weight) || weight < 0.0 ||
	    weight > MAX_WEIGHT)
		return bad_item(error, "bad weight");
	enchantments = g_variant_lookup_value(state, "enchantments", G_VARIANT_TYPE("a(ii)"));
	if (enchantments == NULL || g_variant_n_children(enchantments) > MAX_ENCHANTMENTS)
		return bad_item(error, "bad enchantments");

	/* goods the market never takes: gold (the purse holds it) and quest items */
	if (group == LF_ITEM_GROUP_CURRENCY)
		return bad_item(error, "gold goes through the purse, not as an item");
	if (group == LF_ITEM_GROUP_QUEST_ITEMS)
		return bad_item(error, "quest items cannot be traded");

	magic = g_variant_lookup_value(state, "magic", NULL);
	if (magic != NULL) {
		g_autoptr(GVariant) custom = NULL;
		guint64 quest_uid;
		const gchar *custom_name;

		if (!g_variant_is_of_type(magic, G_VARIANT_TYPE_VARDICT))
			return bad_item(error, "bad magic properties");
		if (g_variant_lookup(magic, "quest-uid", "t", &quest_uid) && quest_uid != 0)
			return bad_item(error, "quest items cannot be traded");
		if (g_variant_lookup(magic, "name", "&s", &custom_name) && custom_name[0] != '\0' &&
		    !name_ok(custom_name))
			return bad_item(error, "bad custom name");
		custom = g_variant_lookup_value(magic, "custom", NULL);
		if (custom != NULL && (!g_variant_is_of_type(custom, G_VARIANT_TYPE("a(ss)")) ||
		                       g_variant_n_children(custom) > MAX_ENCHANTMENTS))
			return bad_item(error, "bad custom enchantments");
	}
	gear = g_variant_lookup_value(state, "gear", NULL);
	if (gear != NULL) {
		const gchar *tier;
		LfItemTier parsed;

		if (!g_variant_is_of_type(gear, G_VARIANT_TYPE_VARDICT))
			return bad_item(error, "bad gear properties");
		if (g_variant_lookup(gear, "tier", "&s", &tier) && !lf_item_tier_from_nick(tier, &parsed))
			return bad_item(error, "unknown tier");
	}
	return TRUE;
}

/* the tier written in the state's gear dictionary, NONE without one */
static LfItemTier
state_tier(GVariant *state)
{
	g_autoptr(GVariant) gear = NULL;
	const gchar *nick;
	LfItemTier tier;

	gear = g_variant_lookup_value(state, "gear", G_VARIANT_TYPE_VARDICT);
	if (gear != NULL && g_variant_lookup(gear, "tier", "&s", &nick) &&
	    lf_item_tier_from_nick(nick, &tier))
		return tier;
	return LF_ITEM_TIER_NONE;
}

static LfMarketItem *
rules_claim_item(
	LfServerItemAuthority  *authority,
	const gchar            *account,
	GVariant               *state,
	const gchar            *name,
	const gchar            *slot,
	GError                **error
){
	LfServerItemRules *self;
	g_autofree gchar *slot_class = NULL;
	gint32 group;
	gint32 group_index;
	gint32 value;

	self = LF_SERVER_ITEM_RULES(authority);
	(void)account;
	if (!lf_server_item_rules_check_state(state, error))
		return NULL;
	g_variant_lookup(state, "group", "i", &group);
	g_variant_lookup(state, "group-index", "i", &group_index);
	g_variant_lookup(state, "value", "i", &value);

	if (self->templates != NULL) {
		g_autoptr(LfItem) item = NULL;
		g_autoptr(GError) local = NULL;
		g_autofree gchar *item_name = NULL;
		const gchar *slot_nick;

		/* the templates know the item: its own name, slot, tier and value win */
		item = lf_item_new_from_state(self->templates, state, &local);
		if (item == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "item: %s", local->message);
			return NULL;
		}
		{
			gint32 template_index;
			gint canonical_index;

			/* the template decides the group: a state naming another is a lie */
			g_variant_lookup(state, "template", "i", &template_index);
			if (lf_item_template_table_get_group(self->templates, template_index, &canonical_index) !=
			    (LfItemGroup)group || canonical_index != group_index) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "item: its template does not match its group");
				return NULL;
			}
		}
		if (lf_item_get_group(item) != (LfItemGroup)group ||
		    lf_item_get_group_index(item) != group_index) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "item: its template does not match its group");
			return NULL;
		}
		slot_nick = lf_enum_to_nick(LF_TYPE_EQUIP_SLOT, (gint)lf_item_get_equip_slot(item));
		slot_class = lf_market_slot_class(slot_nick);
		item_name = lf_item_get_name(item);
		return lf_market_item_new(state, item_name, group, group_index,
		                          lf_item_get_tier(item), slot_class, (gint64)lf_item_get_value(item));
	}

	/* without templates the client's name and slot are checked, not believed */
	if (name != NULL && name[0] != '\0' && !name_ok(name)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "item: bad name");
		return NULL;
	}
	if (slot != NULL && slot[0] != '\0') {
		gint parsed;

		if (!lf_enum_from_nick(LF_TYPE_EQUIP_SLOT, slot, &parsed)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "item: unknown slot");
			return NULL;
		}
	}
	slot_class = lf_market_slot_class(slot != NULL && slot[0] != '\0' ? slot : "none");
	return lf_market_item_new(state, name != NULL && name[0] != '\0' ? name : "item",
	                          group, group_index, state_tier(state), slot_class, (gint64)value);
}

static gboolean
rules_claim_gold(
	LfServerItemAuthority  *authority,
	const gchar            *account,
	gint64                  coins,
	GError                **error
){
	LfServerItemRules *self;

	self = LF_SERVER_ITEM_RULES(authority);
	(void)account;
	if (coins <= 0 || coins > self->max_gold) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "gold: one deposit holds 1 to %" G_GINT64_FORMAT " pieces", self->max_gold);
		return FALSE;
	}
	return TRUE;
}

static void
lf_server_item_rules_authority_init(LfServerItemAuthorityInterface *iface)
{
	/* nothing to release: without server-side characters the client adds it */
	iface->claim_item = rules_claim_item;
	iface->claim_gold = rules_claim_gold;
	iface->release_item = NULL;
	iface->release_gold = NULL;
	/* materials: the crafting server checks them against the table */
	iface->claim_materials = NULL;
	iface->release_materials = NULL;
}

static void
lf_server_item_rules_finalize(GObject *object)
{
	g_clear_object(&LF_SERVER_ITEM_RULES(object)->templates);
	G_OBJECT_CLASS(lf_server_item_rules_parent_class)->finalize(object);
}

static void
lf_server_item_rules_class_init(LfServerItemRulesClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_server_item_rules_finalize;
}

static void
lf_server_item_rules_init(LfServerItemRules *self)
{
	self->max_gold = 1000000;
}

LfServerItemRules *
lf_server_item_rules_new(
	LfItemTemplateTable *templates,
	gint64               max_gold
){
	LfServerItemRules *self;

	self = (LfServerItemRules *)g_object_new(LF_TYPE_SERVER_ITEM_RULES, NULL);
	if (templates != NULL)
		self->templates = (LfItemTemplateTable *)g_object_ref(templates);
	self->max_gold = max_gold > 0 ? max_gold : 1;
	return self;
}
