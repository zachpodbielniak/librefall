/*
 * lf-coords.c - Daggerfall <-> engine coordinate conventions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"

#include <math.h>

void
lf_coords_df_to_engine(
	const gfloat *df,
	gfloat       *out
){
	out[0] = df[0] * LF_WORLD_SCALE;
	out[1] = -df[1] * LF_WORLD_SCALE;
	out[2] = -df[2] * LF_WORLD_SCALE;
}

void
lf_coords_df_normal_to_engine(
	const gfloat *df,
	gfloat       *out
){
	gfloat len;

	out[0] = df[0];
	out[1] = -df[1];
	out[2] = -df[2];

	len = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
	if (len > 0.0f) {
		out[0] /= len;
		out[1] /= len;
		out[2] /= len;
	}
}
