/*
 * lf-decals-private.h - the decals' lighting, for the tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.
 */

#ifndef LF_DECALS_PRIVATE_H
#define LF_DECALS_PRIVATE_H

#include "librefall.h"

#include <libregnum.h>

G_BEGIN_DECLS

/*
 * lf_decals_light_at:
 * The light a decal receives per channel (0.05 .. 1): @lights' own model
 * at the decal's centre on its normal (the brighter of its two faces, a
 * splat is drawn double sided); the uniform @shade without lights.
 */
void
lf_decals_light_at(
	const LfDecal *decal,
	LrgLightSet   *lights,
	gfloat         shade,
	gfloat        *out
);

G_END_DECLS

#endif /* LF_DECALS_PRIVATE_H */
