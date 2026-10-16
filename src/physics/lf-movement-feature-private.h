/*
 * lf-movement-feature-private.h - the "movement" built-in feature
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected; registered by
 * lf_feature_registry_ensure_builtin().  Movement lane: the windowed
 * game's interim wiring of LfMovement and LfWaterRenderer until the
 * session and the game own them (docs/design/lane-requests/movement.org).
 */

#ifndef LF_MOVEMENT_FEATURE_PRIVATE_H
#define LF_MOVEMENT_FEATURE_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

#define LF_TYPE_FEATURE_MOVEMENT (lf_feature_movement_get_type())
G_DECLARE_FINAL_TYPE(LfFeatureMovement, lf_feature_movement, LF, FEATURE_MOVEMENT, LfFeature)

G_END_DECLS

#endif /* LF_MOVEMENT_FEATURE_PRIVATE_H */
