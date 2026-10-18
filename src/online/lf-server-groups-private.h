/*
 * lf-server-groups-private.h - how the server makes its groups
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.3.  Not installed, not scanned.
 */

#ifndef LF_SERVER_GROUPS_PRIVATE_H
#define LF_SERVER_GROUPS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_server_groups_new:
 * The groups of @server (borrowed: the server owns its groups); they
 * follow its "player-joined" and "player-left" signals.  lf_server_new()
 * makes them and loads them from the store.
 */
LfServerGroups *
lf_server_groups_new(LfServer *server);

G_END_DECLS

#endif /* LF_SERVER_GROUPS_PRIVATE_H */
