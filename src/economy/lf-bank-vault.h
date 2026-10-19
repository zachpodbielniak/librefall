/*
 * lf-bank-vault.h - a vault of items at every region's bank (the gaps
 * unit, G4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall's banks keep gold and letters of credit only.  With
 * `wallet.bank-vault` on, every region's bank also keeps up to
 * %LF_BANK_VAULT_SLOTS of the player's items: put in and taken out at the
 * bank's window, saved with the game (section "bank-vault").  What is in
 * a vault can always be taken out, also with the option off.  Online
 * the realm character has a vault of its own on the realm (see
 * docs/economy/bank-vault.org).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BANK_VAULT_H
#define LF_BANK_VAULT_H

#include <glib-object.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_BANK_VAULT_SLOTS:
 *
 * The most items one region's vault keeps.
 */
#define LF_BANK_VAULT_SLOTS (40)

/**
 * LF_BANK_VAULT_SAVE_SECTION:
 *
 * The save section of the vaults ("bank-vault", version 1).
 */
#define LF_BANK_VAULT_SAVE_SECTION "bank-vault"

#define LF_TYPE_BANK_VAULT (lf_bank_vault_get_type())
G_DECLARE_FINAL_TYPE(LfBankVault, lf_bank_vault, LF, BANK_VAULT, GObject)

/**
 * lf_bank_vault_new:
 * @templates: (nullable): the item templates restored items are built
 *   with
 *
 * A vault apart from a session (tests); it is enabled (the session's is
 * enabled by `wallet.bank-vault`).
 *
 * Returns: (transfer full): the vaults, all empty
 */
LfBankVault *
lf_bank_vault_new(LfItemTemplateTable *templates);

/**
 * lf_bank_vault_attach:
 * @session: an #LfSession
 *
 * The session's vaults: made on first use, saved as
 * %LF_BANK_VAULT_SAVE_SECTION, emptied by a new game (and by loading a
 * save without the section).
 *
 * Returns: (transfer none): the vaults
 */
LfBankVault *
lf_bank_vault_attach(LfSession *session);

/**
 * lf_bank_vault_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's vaults, %NULL
 *   before lf_bank_vault_attach()
 */
LfBankVault *
lf_bank_vault_get_for_session(LfSession *session);

/**
 * lf_bank_vault_is_enabled:
 * @self: an #LfBankVault
 *
 * Returns: whether items may be put in (`wallet.bank-vault`)
 */
gboolean
lf_bank_vault_is_enabled(LfBankVault *self);

/**
 * lf_bank_vault_get_count:
 * @self: an #LfBankVault
 * @region: a region index (0 .. %LF_REGION_COUNT - 1)
 *
 * Returns: how many items the region's vault keeps
 */
guint
lf_bank_vault_get_count(
	LfBankVault *self,
	gint         region
);

/**
 * lf_bank_vault_get_item:
 * @self: an #LfBankVault
 * @region: a region index
 * @index: an index below lf_bank_vault_get_count()
 *
 * Returns: (transfer none) (nullable): the item
 */
LfItem *
lf_bank_vault_get_item(
	LfBankVault *self,
	gint         region,
	guint        index
);

/**
 * lf_bank_vault_deposit:
 * @self: an #LfBankVault
 * @region: a region index
 * @owner: the entity whose pack holds @item
 * @item: an item of @owner's pack: not worn, not gold, not a quest item
 * @error: return location for a #GError
 *
 * Moves the item from the pack into the region's vault.
 *
 * Returns: %TRUE when moved; %LF_ERROR_NOT_ALLOWED with the vaults off or
 *   the vault full, %LF_ERROR_FAILED for an item a vault does not keep,
 *   %LF_ERROR_NOT_FOUND for one the pack does not hold
 */
gboolean
lf_bank_vault_deposit(
	LfBankVault  *self,
	gint          region,
	LfEntity     *owner,
	LfItem       *item,
	GError      **error
);

/**
 * lf_bank_vault_withdraw:
 * @self: an #LfBankVault
 * @region: a region index
 * @index: the vault's item
 * @owner: the entity whose pack takes it
 * @error: return location for a #GError
 *
 * Moves the item from the region's vault into the pack (allowed with the
 * vaults off too).
 *
 * Returns: %TRUE when moved; %LF_ERROR_NOT_FOUND for no such item
 */
gboolean
lf_bank_vault_withdraw(
	LfBankVault  *self,
	gint          region,
	guint         index,
	LfEntity     *owner,
	GError      **error
);

/**
 * lf_bank_vault_save_state:
 * @self: an #LfBankVault
 *
 * Returns: (transfer full): the section's state, a{sv}: "regions"
 *   a(iav): per region that keeps anything its index and its items'
 *   states (lf_item_save_state())
 */
GVariant *
lf_bank_vault_save_state(LfBankVault *self);

/**
 * lf_bank_vault_restore_state:
 * @self: an #LfBankVault
 * @state: a state of lf_bank_vault_save_state()
 * @error: return location for a #GError
 *
 * Replaces every vault; nothing changes on error.
 *
 * Returns: %TRUE when restored
 */
gboolean
lf_bank_vault_restore_state(
	LfBankVault  *self,
	GVariant     *state,
	GError      **error
);

/**
 * lf_bank_vault_reset:
 * @self: an #LfBankVault
 *
 * Empties every vault (a new game).
 */
void
lf_bank_vault_reset(LfBankVault *self);

G_END_DECLS

#endif /* LF_BANK_VAULT_H */
