/*
 * lf-server-character-authority.c - the realm characters as the market's
 * item authority
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 integration (U18.4).  Every claim first passes the wrapped rules
 * (the structural checks and, with templates, the item's own name, slot,
 * tier and value); only then does the realm character give the goods up,
 * so a refused claim never touches the character.  Releases always reach
 * the wrapped authority too (the rules release nothing).
 */

#include "librefall.h"
#include "online/lf-server-world-private.h"

struct _LfServerCharacterAuthority {
	GObject                parent_instance;
	LfServerWorld         *world;   /* borrowed: the server owns it */
	LfServerItemAuthority *rules;   /* owned */
};

static void lf_server_character_authority_iface_init(LfServerItemAuthorityInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfServerCharacterAuthority, lf_server_character_authority, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_SERVER_ITEM_AUTHORITY, lf_server_character_authority_iface_init))

/*
 * claim_item:
 * The rules check the item the game names; an imported realm character
 * must then hold it (uid and template), and the market item is made
 * again from the realm's own stored state (the game's copy may differ in
 * condition or claim more), checked by the rules once more.
 */
static LfMarketItem *
claim_item(
	LfServerItemAuthority  *authority,
	const gchar            *account,
	GVariant               *state,
	const gchar            *name,
	const gchar            *slot,
	GError                **error
){
	LfServerCharacterAuthority *self;
	g_autoptr(LfMarketItem) offered = NULL;
	g_autoptr(GVariant) held = NULL;
	LfMarketItem *item;
	guint64 id;

	self = LF_SERVER_CHARACTER_AUTHORITY(authority);
	offered = lf_server_item_authority_claim_item(self->rules, account, state, name, slot, error);
	if (offered == NULL || !lf_server_world_holds_goods(self->world, account))
		return g_steal_pointer(&offered);
	held = lf_server_world_find_item(self->world, account, state, &id, error);
	if (held == NULL)
		return NULL;
	item = lf_server_item_authority_claim_item(self->rules, account, held, name, slot, error);
	if (item == NULL)
		return NULL;
	if (!lf_server_world_remove_item(self->world, account, id)) {
		lf_market_item_unref(item);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "item: your realm character does not hold it");
		return NULL;
	}
	return item;
}

static gboolean
claim_gold(
	LfServerItemAuthority  *authority,
	const gchar            *account,
	gint64                  coins,
	GError                **error
){
	LfServerCharacterAuthority *self;

	self = LF_SERVER_CHARACTER_AUTHORITY(authority);
	if (!lf_server_item_authority_claim_gold(self->rules, account, coins, error))
		return FALSE;
	if (!lf_server_world_holds_goods(self->world, account))
		return TRUE;
	return lf_server_world_take_gold(self->world, account, coins, error);
}

static void
release_item(
	LfServerItemAuthority *authority,
	const gchar           *account,
	LfMarketItem          *item
){
	LfServerCharacterAuthority *self;

	self = LF_SERVER_CHARACTER_AUTHORITY(authority);
	lf_server_item_authority_release_item(self->rules, account, item);
	if (!lf_server_world_holds_goods(self->world, account))
		return;
	/* the market sends the goods to the game itself: no grant here */
	lf_server_world_add_item(self->world, account, lf_market_item_get_state(item),
	                         lf_market_item_get_name(item), (guint8)lf_market_item_get_tier(item),
	                         (guint32)CLAMP(lf_market_item_get_value(item), (gint64)0, (gint64)G_MAXUINT32));
}

static void
release_gold(
	LfServerItemAuthority *authority,
	const gchar           *account,
	gint64                 coins
){
	LfServerCharacterAuthority *self;

	self = LF_SERVER_CHARACTER_AUTHORITY(authority);
	lf_server_item_authority_release_gold(self->rules, account, coins);
	if (lf_server_world_holds_goods(self->world, account))
		lf_server_world_add_gold(self->world, account, coins);
}

static gboolean
claim_materials(
	LfServerItemAuthority  *authority,
	const gchar            *account,
	const gchar            *material,
	LfItemTier              tier,
	gint64                  count,
	GError                **error
){
	LfServerCharacterAuthority *self;
	g_autofree gchar *resource = NULL;

	self = LF_SERVER_CHARACTER_AUTHORITY(authority);
	if (!lf_server_item_authority_claim_materials(self->rules, account, material, tier, count, error))
		return FALSE;
	if (!lf_server_world_holds_materials(self->world, account))
		return TRUE;
	resource = lf_craft_material_resource(material, tier);
	if (resource == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "materials: no such material");
		return FALSE;
	}
	return lf_server_world_take_materials(self->world, account, resource, count, error);
}

static void
release_materials(
	LfServerItemAuthority *authority,
	const gchar           *account,
	const gchar           *material,
	LfItemTier             tier,
	gint64                 count
){
	LfServerCharacterAuthority *self;
	g_autofree gchar *resource = NULL;

	self = LF_SERVER_CHARACTER_AUTHORITY(authority);
	lf_server_item_authority_release_materials(self->rules, account, material, tier, count);
	if (!lf_server_world_holds_materials(self->world, account))
		return;
	resource = lf_craft_material_resource(material, tier);
	if (resource != NULL)
		lf_server_world_add_materials(self->world, account, resource, count);
}

static void
lf_server_character_authority_iface_init(LfServerItemAuthorityInterface *iface)
{
	iface->claim_item = claim_item;
	iface->claim_gold = claim_gold;
	iface->release_item = release_item;
	iface->release_gold = release_gold;
	iface->claim_materials = claim_materials;
	iface->release_materials = release_materials;
}

static void
lf_server_character_authority_finalize(GObject *object)
{
	g_clear_object(&LF_SERVER_CHARACTER_AUTHORITY(object)->rules);
	G_OBJECT_CLASS(lf_server_character_authority_parent_class)->finalize(object);
}

static void
lf_server_character_authority_class_init(LfServerCharacterAuthorityClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_server_character_authority_finalize;
}

static void
lf_server_character_authority_init(LfServerCharacterAuthority *self)
{
	(void)self;
}

LfServerCharacterAuthority *
lf_server_character_authority_new(
	LfServerWorld          *world,
	LfServerItemAuthority  *rules
){
	LfServerCharacterAuthority *self;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(world), NULL);
	g_return_val_if_fail(LF_IS_SERVER_ITEM_AUTHORITY(rules), NULL);

	self = (LfServerCharacterAuthority *)g_object_new(LF_TYPE_SERVER_CHARACTER_AUTHORITY, NULL);
	self->world = world;
	self->rules = (LfServerItemAuthority *)g_object_ref(rules);
	return self;
}

LfServerItemAuthority *
lf_server_character_authority_get_rules(LfServerCharacterAuthority *self)
{
	g_return_val_if_fail(LF_IS_SERVER_CHARACTER_AUTHORITY(self), NULL);
	return self->rules;
}
