/*
 * lf-death.c - what happens when an entity dies
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.5's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

/* M3 contract stub: U3.5 implements it */
void
lf_death_handle(
	LfSession *session,
	LfEntity  *entity,
	LfEntity  *killer
){
	g_return_if_fail(LF_IS_SESSION(session));
	(void)entity;
	(void)killer;
}
