/*
 * lf-dump-career.h - printing LfCareer records (lf-dump class, monster)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Private to the lf-dump tool: shared by lf-dump-class.c (which defines
 * the functions) and lf-dump-monster.c.
 */

#ifndef LF_DUMP_CAREER_H
#define LF_DUMP_CAREER_H

#include "lf-dump.h"

G_BEGIN_DECLS

/* one summary line: name, hit points per level, multiplier, attributes */
void
lf_dump_print_career_line(
	const gchar    *label,
	const LfCareer *career
);

/* every decoded field, one per line, plus the raw record as hex */
void
lf_dump_print_career(const LfCareer *career);

G_END_DECLS

#endif /* LF_DUMP_CAREER_H */
