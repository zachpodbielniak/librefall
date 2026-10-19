/*
 * lf-item-tooltips-private.h - internals shared by the tooltip files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef LF_ITEM_TOOLTIPS_PRIVATE_H
#define LF_ITEM_TOOLTIPS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* a section made of a function (also the type of the built-in ones) */
G_GNUC_INTERNAL LfTooltipProvider *
lf_section_provider_new(
	const gchar          *id,
	gint                  priority,
	LfTooltipSectionFunc  func,
	gpointer              user_data,
	GDestroyNotify        notify
);

/* adds the built-in sections (lf-item-tooltip-sections.c) */
G_GNUC_INTERNAL void
lf_item_tooltips_register_builtin(LfItemTooltips *self);

G_END_DECLS

#endif /* LF_ITEM_TOOLTIPS_PRIVATE_H */
