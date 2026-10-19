/*
 * lf-feature-online-private.h - the "online" feature
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  Not installed and not introspected; registered by
 * lf_feature_registry_ensure_builtin().  Off by default: offline play
 * never creates a client.
 */

#ifndef LF_FEATURE_ONLINE_PRIVATE_H
#define LF_FEATURE_ONLINE_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

#define LF_TYPE_FEATURE_ONLINE (lf_feature_online_get_type())
G_DECLARE_FINAL_TYPE(LfFeatureOnline, lf_feature_online, LF, FEATURE_ONLINE, LfFeature)

/* the session data key under which the active feature leaves its client
 * (borrowed; the script module reads it) */
#define LF_FEATURE_ONLINE_CLIENT_KEY "lf-online-client"

/* M18: the session data key of the session's LfOnlineGoods (borrowed;
 * the lf.market script module reads it) */
#define LF_FEATURE_ONLINE_GOODS_KEY "lf-online-goods"

/* M18 (U18.2): the session data key of the session's LfOnlineCrafting
 * (borrowed; the lf.crafting script module reads it) */
#define LF_FEATURE_ONLINE_CRAFTING_KEY "lf-online-crafting"
/* M18 (U18.3): the session data key of the active feature's estate
 * service (borrowed; the realty window and lf.realty use it) */
#define LF_FEATURE_ONLINE_ESTATE_KEY "lf-online-estate"

G_END_DECLS

#endif /* LF_FEATURE_ONLINE_PRIVATE_H */
