/*
 * lf-server-character-authority.h - the realm characters as the market's
 * item authority
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18's integration (U18.4), the seam U18.1 left for M17's realm
 * characters: an #LfServerItemAuthority on #LfServerWorld's realm
 * characters, wrapping the structural rules (#LfServerItemRules) the
 * market had.  For an account whose realm character is imported the
 * server, not the game, decides what enters and leaves the market: an
 * item listed, offered or put in a trade must be one the realm
 * character holds (matched by the item state's uid and template, and
 * the market item is made from the realm's stored state); gold comes
 * out of and goes back into the realm character's gold; items and gold
 * leaving the market go into the realm character as well as to the
 * game.  Materials (U18.2's realm materials) likewise once the account
 * imported its crafts (the professions and materials bag, once).  A
 * guest, or an account that never imported, trades from its game's pack
 * as in U18.1: the rules alone.  See docs/online/market.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_CHARACTER_AUTHORITY_H
#define LF_SERVER_CHARACTER_AUTHORITY_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-server-item-authority.h"
#include "online/lf-server-world.h"

G_BEGIN_DECLS

#define LF_TYPE_SERVER_CHARACTER_AUTHORITY (lf_server_character_authority_get_type())
G_DECLARE_FINAL_TYPE(LfServerCharacterAuthority, lf_server_character_authority, LF,
                     SERVER_CHARACTER_AUTHORITY, GObject)

/**
 * lf_server_character_authority_new:
 * @world: the server's shared world (borrowed: the server owns both)
 * @rules: the authority it wraps for validation (the market's
 *   #LfServerItemRules), referenced
 *
 * Returns: (transfer full): the authority
 */
LfServerCharacterAuthority *
lf_server_character_authority_new(
	LfServerWorld          *world,
	LfServerItemAuthority  *rules
);

/**
 * lf_server_character_authority_get_rules:
 * @self: an #LfServerCharacterAuthority
 *
 * Returns: (transfer none): the wrapped authority
 */
LfServerItemAuthority *
lf_server_character_authority_get_rules(LfServerCharacterAuthority *self);

G_END_DECLS

#endif /* LF_SERVER_CHARACTER_AUTHORITY_H */
