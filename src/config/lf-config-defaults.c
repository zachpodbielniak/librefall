/*
 * lf-config-defaults.c - embedded configuration templates
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The generated header defines a static string built from
 * data/default-config.c by rules.mk; it is included in exactly one
 * translation unit so the text is stored once.
 */

#include "librefall.h"
#include "lf-default-config.h"

const gchar *
lf_config_get_default_c_source(void)
{
	return lf_default_c_config;
}
