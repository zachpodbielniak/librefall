/*
 * lf-bank-vault.c - a vault of items at every region's bank (the gaps
 * unit, G4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One LfItemCollection per region, made when the region first keeps
 * something.  Deposits check the item the way the market does (carried,
 * not worn, not gold, no quest item); withdrawals are always allowed, so
 * turning the option off never traps an item.  The save section keeps
 * the items' saved states, read back with the session's templates.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"

#define VAULT_DATA_KEY "lf-bank-vault"
#define VAULT_OWNER    "bank-vault"

struct _LfBankVault {
	GObject              parent_instance;
	LfSession           *session;    /* weak; NULL apart from a session */
	LfItemTemplateTable *templates;
	GHashTable          *regions;    /* GINT region -> LfItemCollection */
	gboolean             loaded;     /* the section was read in this load */
	LfHookBus           *hooks;
	GArray              *hook_ids;
};

G_DEFINE_FINAL_TYPE(LfBankVault, lf_bank_vault, G_TYPE_OBJECT)

static void
lf_bank_vault_dispose(GObject *object)
{
	LfBankVault *self;
	guint i;

	self = LF_BANK_VAULT(object);
	for (i = 0; self->hooks != NULL && i < self->hook_ids->len; i++)
		lf_hook_bus_disconnect(self->hooks, g_array_index(self->hook_ids, guint, i));
	g_array_set_size(self->hook_ids, 0);
	g_clear_object(&self->hooks);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->templates);
	G_OBJECT_CLASS(lf_bank_vault_parent_class)->dispose(object);
}

static void
lf_bank_vault_finalize(GObject *object)
{
	LfBankVault *self;

	self = LF_BANK_VAULT(object);
	g_hash_table_unref(self->regions);
	g_array_unref(self->hook_ids);
	G_OBJECT_CLASS(lf_bank_vault_parent_class)->finalize(object);
}

static void
lf_bank_vault_class_init(LfBankVaultClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_bank_vault_dispose;
	object_class->finalize = lf_bank_vault_finalize;
}

static void
lf_bank_vault_init(LfBankVault *self)
{
	self->regions = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_object_unref);
	self->hook_ids = g_array_new(FALSE, FALSE, sizeof(guint));
}

LfBankVault *
lf_bank_vault_new(LfItemTemplateTable *templates)
{
	LfBankVault *self;

	self = (LfBankVault *)g_object_new(LF_TYPE_BANK_VAULT, NULL);
	if (templates != NULL)
		self->templates = (LfItemTemplateTable *)g_object_ref(templates);
	return self;
}

gboolean
lf_bank_vault_is_enabled(LfBankVault *self)
{
	gboolean enabled;

	g_return_val_if_fail(LF_IS_BANK_VAULT(self), FALSE);
	/* apart from a session (tests) the vaults are on */
	if (self->session == NULL || lf_session_get_config(self->session) == NULL)
		return TRUE;
	g_object_get(lf_session_get_config(self->session), "wallet-bank-vault", &enabled, NULL);
	return enabled;
}

static gboolean
region_ok(gint region)
{
	return region >= 0 && region < LF_REGION_COUNT;
}

/* the region's vault, made when @make */
static LfItemCollection *
vault_of(
	LfBankVault *self,
	gint         region,
	gboolean     make
){
	LfItemCollection *vault;

	vault = (LfItemCollection *)g_hash_table_lookup(self->regions, GINT_TO_POINTER(region));
	if (vault == NULL && make) {
		vault = lf_item_collection_new();
		g_hash_table_replace(self->regions, GINT_TO_POINTER(region), vault);
	}
	return vault;
}

guint
lf_bank_vault_get_count(
	LfBankVault *self,
	gint         region
){
	LfItemCollection *vault;

	g_return_val_if_fail(LF_IS_BANK_VAULT(self), 0);
	vault = vault_of(self, region, FALSE);
	return vault != NULL ? lf_item_collection_get_count(vault) : 0;
}

LfItem *
lf_bank_vault_get_item(
	LfBankVault *self,
	gint         region,
	guint        index
){
	LfItemCollection *vault;

	g_return_val_if_fail(LF_IS_BANK_VAULT(self), NULL);
	vault = vault_of(self, region, FALSE);
	if (vault == NULL || index >= lf_item_collection_get_count(vault))
		return NULL;
	return lf_item_collection_get_item(vault, index);
}

gboolean
lf_bank_vault_deposit(
	LfBankVault  *self,
	gint          region,
	LfEntity     *owner,
	LfItem       *item,
	GError      **error
){
	LfItemCollection *pack;

	g_return_val_if_fail(LF_IS_BANK_VAULT(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(owner), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	if (!lf_bank_vault_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s", LF_TR("This bank keeps no items."));
		return FALSE;
	}
	if (!region_ok(region)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s", LF_TR("There is no bank here."));
		return FALSE;
	}
	pack = lf_entity_get_items(owner);
	if (pack == NULL || !lf_item_collection_contains(pack, item)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s", LF_TR("You do not carry that."));
		return FALSE;
	}
	if (lf_entity_get_equipment(owner) != NULL &&
	    lf_equip_table_get_slot(lf_entity_get_equipment(owner), item) != LF_EQUIP_SLOT_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("Take it off first."));
		return FALSE;
	}
	if (lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("Gold goes into your account."));
		return FALSE;
	}
	if (lf_item_get_group(item) == LF_ITEM_GROUP_QUEST_ITEMS || lf_item_get_quest_uid(item) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("The bank does not keep quest items."));
		return FALSE;
	}
	if (lf_bank_vault_get_count(self, region) >= LF_BANK_VAULT_SLOTS) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s", LF_TR("Your vault here is full."));
		return FALSE;
	}
	/* the vault takes its reference before the pack lets go */
	if (!lf_item_collection_transfer(pack, item, vault_of(self, region, TRUE))) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("The bank could not take it."));
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_bank_vault_withdraw(
	LfBankVault  *self,
	gint          region,
	guint         index,
	LfEntity     *owner,
	GError      **error
){
	LfItemCollection *vault;
	LfItem *item;

	g_return_val_if_fail(LF_IS_BANK_VAULT(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(owner), FALSE);

	vault = vault_of(self, region, FALSE);
	item = vault != NULL && index < lf_item_collection_get_count(vault)
	       ? lf_item_collection_get_item(vault, index) : NULL;
	if (item == NULL || lf_entity_get_items(owner) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s", LF_TR("Your vault holds no such item."));
		return FALSE;
	}
	if (!lf_item_collection_transfer(vault, item, lf_entity_get_items(owner))) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("The bank could not hand it over."));
		return FALSE;
	}
	return TRUE;
}

GVariant *
lf_bank_vault_save_state(LfBankVault *self)
{
	GVariantBuilder regions;
	GVariantDict dict;
	gint region;

	g_return_val_if_fail(LF_IS_BANK_VAULT(self), NULL);

	g_variant_builder_init(&regions, G_VARIANT_TYPE("a(iav)"));
	/* in region order, so a save is the same every time */
	for (region = 0; region < LF_REGION_COUNT; region++) {
		LfItemCollection *vault;
		g_autoptr(GVariant) items = NULL;

		vault = vault_of(self, region, FALSE);
		if (vault == NULL || lf_item_collection_get_count(vault) == 0)
			continue;
		items = lf_item_collection_save_state(vault);
		g_variant_builder_add(&regions, "(i@av)", (gint32)region, items);
	}
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "regions", g_variant_builder_end(&regions));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

gboolean
lf_bank_vault_restore_state(
	LfBankVault  *self,
	GVariant     *state,
	GError      **error
){
	g_autoptr(GHashTable) restored = NULL;
	g_autoptr(GVariant) regions = NULL;
	GVariantIter iter;
	gint32 region;
	GVariant *items;

	g_return_val_if_fail(LF_IS_BANK_VAULT(self), FALSE);

	if (state == NULL || !g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) ||
	    (regions = g_variant_lookup_value(state, "regions", G_VARIANT_TYPE("a(iav)"))) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "bank vault: no regions");
		return FALSE;
	}
	/* every region read before any replaces what the vaults hold */
	restored = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_object_unref);
	g_variant_iter_init(&iter, regions);
	while (g_variant_iter_next(&iter, "(i@av)", &region, &items)) {
		g_autoptr(GVariant) owned = items;
		g_autoptr(LfItemCollection) vault = NULL;

		if (!region_ok(region) || g_hash_table_contains(restored, GINT_TO_POINTER(region)) ||
		    g_variant_n_children(owned) > LF_BANK_VAULT_SLOTS) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "bank vault: a bad region %d", region);
			return FALSE;
		}
		vault = lf_item_collection_new();
		if (!lf_item_collection_restore_state(vault, self->templates, owned, error))
			return FALSE;
		g_hash_table_replace(restored, GINT_TO_POINTER(region), g_steal_pointer(&vault));
	}
	g_hash_table_unref(self->regions);
	self->regions = g_steal_pointer(&restored);
	return TRUE;
}

void
lf_bank_vault_reset(LfBankVault *self)
{
	g_return_if_fail(LF_IS_BANK_VAULT(self));
	g_hash_table_remove_all(self->regions);
}

/* --- the session ---------------------------------------------------------- */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_bank_vault_save_state(LF_BANK_VAULT(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	LfBankVault *self;

	self = LF_BANK_VAULT(user_data);
	self->loaded = TRUE;
	return lf_bank_vault_restore_state(self, state, error);
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_bank_vault_reset(LF_BANK_VAULT(user_data));
	LF_BANK_VAULT(user_data)->loaded = FALSE;
	return FALSE;
}

/* after every section: a save without one keeps nothing in any vault */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBankVault *self;

	(void)event;
	self = LF_BANK_VAULT(user_data);
	if (!self->loaded)
		lf_bank_vault_reset(self);
	self->loaded = FALSE;
	return FALSE;
}

LfBankVault *
lf_bank_vault_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfBankVault *)g_object_get_data(G_OBJECT(session), VAULT_DATA_KEY);
}

LfBankVault *
lf_bank_vault_attach(LfSession *session)
{
	LfBankVault *self;
	LfSaveGame *save;
	guint id;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_bank_vault_get_for_session(session);
	if (self != NULL)
		return self;
	self = lf_bank_vault_new(lf_session_get_item_templates(session));
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), VAULT_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, VAULT_OWNER, on_new_game, self, NULL, 0);
		g_array_append_val(self->hook_ids, id);
		id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, VAULT_OWNER, on_load, self, NULL,
		                              LF_HOOK_PRIORITY_LATE);
		g_array_append_val(self->hook_ids, id);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_BANK_VAULT_SAVE_SECTION, LF_SAVE_VERSION_BANK_VAULT,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	return self;
}
