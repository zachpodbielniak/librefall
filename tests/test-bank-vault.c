/*
 * test-bank-vault.c - the banks' item vaults (the gaps unit, G4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is checked: putting items in and taking them out of a region's
 * vault (worn items, gold and quest items refused, a full vault, an
 * unknown region, another region's vault apart); the save section's
 * state round-trips (items, stacks and regions back as they were, a
 * malformed state changes nothing); the section is registered at
 * version 1; a session's vault follows wallet.bank-vault for deposits
 * and always lets items out.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>

#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"
#include "save/lf-save-migrations-private.h"

static LfItem *
weapon(
	LfItemTemplateTable *table,
	gint                 index
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new_weapon(table, index, 0, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

static void
test_deposit_withdraw(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfBankVault) vault = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfItem) dagger = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) gold = NULL;
	g_autoptr(GError) error = NULL;
	LfItemCollection *pack;
	guint i;

	table = lf_ti_template_table();
	vault = lf_bank_vault_new(table);
	player = lf_player_new("Wren", NULL);
	pack = lf_entity_get_items(LF_ENTITY(player));
	dagger = weapon(table, 0);
	sword = weapon(table, 2);
	gold = lf_item_new_gold(table, 30);
	lf_item_collection_add(pack, dagger);
	lf_item_collection_add(pack, sword);
	lf_item_collection_add(pack, gold);
	g_assert_true(lf_bank_vault_is_enabled(vault));

	/* refusals: no bank, gold, worn, not carried */
	g_assert_false(lf_bank_vault_deposit(vault, LF_REGION_COUNT, LF_ENTITY(player), dagger, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_bank_vault_deposit(vault, 17, LF_ENTITY(player), gold, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(player)), sword, NULL), !=,
	                LF_EQUIP_SLOT_NONE);
	g_assert_false(lf_bank_vault_deposit(vault, 17, LF_ENTITY(player), sword, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_true(lf_equip_table_unequip(lf_entity_get_equipment(LF_ENTITY(player)), sword));

	/* in: out of the pack, into region 17's vault only */
	g_assert_true(lf_bank_vault_deposit(vault, 17, LF_ENTITY(player), dagger, &error));
	g_assert_no_error(error);
	g_assert_false(lf_item_collection_contains(pack, dagger));
	g_assert_cmpuint(lf_bank_vault_get_count(vault, 17), ==, 1);
	g_assert_cmpuint(lf_bank_vault_get_count(vault, 18), ==, 0);
	g_assert_true(lf_bank_vault_get_item(vault, 17, 0) == dagger);
	g_assert_false(lf_bank_vault_deposit(vault, 17, LF_ENTITY(player), dagger, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* out: back into the pack; nothing left to take */
	g_assert_false(lf_bank_vault_withdraw(vault, 18, 0, LF_ENTITY(player), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_bank_vault_withdraw(vault, 17, 0, LF_ENTITY(player), &error));
	g_assert_true(lf_item_collection_contains(pack, dagger));
	g_assert_cmpuint(lf_bank_vault_get_count(vault, 17), ==, 0);

	/* a full vault takes no more */
	for (i = 0; i < LF_BANK_VAULT_SLOTS; i++) {
		g_autoptr(LfItem) one = weapon(table, 1);

		lf_item_collection_add(pack, one);
		g_assert_true(lf_bank_vault_deposit(vault, 3, LF_ENTITY(player), one, &error));
		g_assert_no_error(error);
	}
	g_assert_false(lf_bank_vault_deposit(vault, 3, LF_ENTITY(player), dagger, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

static void
test_round_trip(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfBankVault) vault = NULL;
	g_autoptr(LfBankVault) again = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfItem) dagger = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) second = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *restored = NULL;

	table = lf_ti_template_table();
	vault = lf_bank_vault_new(table);
	player = lf_player_new("Wren", NULL);
	dagger = weapon(table, 0);
	sword = weapon(table, 2);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), dagger);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), sword);
	g_assert_true(lf_bank_vault_deposit(vault, 0, LF_ENTITY(player), dagger, &error));
	g_assert_true(lf_bank_vault_deposit(vault, 61, LF_ENTITY(player), sword, &error));
	g_assert_no_error(error);

	/* saved and read back into other vaults: the same items where they were */
	state = lf_bank_vault_save_state(vault);
	again = lf_bank_vault_new(table);
	g_assert_true(lf_bank_vault_restore_state(again, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_bank_vault_get_count(again, 0), ==, 1);
	g_assert_cmpuint(lf_bank_vault_get_count(again, 61), ==, 1);
	name = lf_item_get_name(dagger);
	restored = lf_item_get_name(lf_bank_vault_get_item(again, 0, 0));
	g_assert_cmpstr(restored, ==, name);
	second = lf_bank_vault_save_state(again);
	g_assert_true(g_variant_equal(state, second));

	/* a malformed state changes nothing */
	bad = g_variant_ref_sink(g_variant_new_parsed("{'regions': <[(int32 99, @av [])]>}"));
	g_assert_false(lf_bank_vault_restore_state(again, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_cmpuint(lf_bank_vault_get_count(again, 0), ==, 1);

	/* the section's version: 1 */
	g_assert_cmpuint(LF_SAVE_VERSION_BANK_VAULT, ==, 1);
	lf_bank_vault_reset(again);
	g_assert_cmpuint(lf_bank_vault_get_count(again, 61), ==, 0);
}

/* the session's vault: wallet.bank-vault for deposits, withdrawals always */
static void
test_session_option(void)
{
	LfTsWorld world;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autofree gchar *dir = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfItem) dagger = NULL;
	g_autoptr(GError) error = NULL;
	LfBankVault *vault;

	dir = g_build_filename(g_get_user_data_dir(), "vault-saves", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	g_object_set(world.config, "debug-seed", 7, "debug-fixed-dt", 1.0 / 60.0, "saves-dir", dir, NULL);
	session = lf_ts_world_new_session(&world);
	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	player = (LfPlayer *)g_object_ref(lf_session_get_player(session));
	vault = lf_bank_vault_get_for_session(session);
	g_assert_nonnull(vault);
	g_assert_true(lf_bank_vault_attach(session) == vault);
	dagger = weapon(lf_session_get_item_templates(session), 0);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), dagger);

	/* classic: off */
	g_assert_false(lf_bank_vault_is_enabled(vault));
	g_assert_false(lf_bank_vault_deposit(vault, 5, LF_ENTITY(player), dagger, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_object_set(lf_session_get_config(session), "wallet-bank-vault", TRUE, NULL);
	g_assert_true(lf_bank_vault_deposit(vault, 5, LF_ENTITY(player), dagger, &error));
	g_assert_no_error(error);
	/* through a real save and load: the section round-trips */
	{
		g_assert_true(lf_save_game_save(lf_session_get_save_game(session), "vault", LF_SAVE_KIND_MANUAL, "Vault",
		                                &error));
		g_assert_no_error(error);
		lf_bank_vault_reset(vault);
		g_assert_cmpuint(lf_bank_vault_get_count(vault, 5), ==, 0);
		g_assert_true(lf_save_game_load(lf_session_get_save_game(session), "vault", &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_bank_vault_get_count(vault, 5), ==, 1);
	}
	/* turned off again: the item still comes out */
	g_object_set(lf_session_get_config(session), "wallet-bank-vault", FALSE, NULL);
	g_assert_true(lf_bank_vault_withdraw(vault, 5, 0, LF_ENTITY(player), &error));
	g_assert_no_error(error);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

int
main(
	int   argc,
	char *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/bank-vault/deposit-withdraw", test_deposit_withdraw);
	g_test_add_func("/bank-vault/round-trip", test_round_trip);
	g_test_add_func("/bank-vault/session-option", test_session_option);
	return g_test_run();
}
