/*
 * lf-feature-builtin-private.h - librefall's built-in features
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected; registered by
 * lf_feature_registry_ensure_builtin().
 */

#ifndef LF_FEATURE_BUILTIN_PRIVATE_H
#define LF_FEATURE_BUILTIN_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

#define LF_TYPE_FEATURE_THIRD_PERSON_BODY (lf_feature_third_person_body_get_type())
G_DECLARE_FINAL_TYPE(LfFeatureThirdPersonBody, lf_feature_third_person_body,
                     LF, FEATURE_THIRD_PERSON_BODY, LfFeature)

#define LF_TYPE_FEATURE_HUD (lf_feature_hud_get_type())
G_DECLARE_FINAL_TYPE(LfFeatureHud, lf_feature_hud, LF, FEATURE_HUD, LfFeature)

G_END_DECLS

#endif /* LF_FEATURE_BUILTIN_PRIVATE_H */
