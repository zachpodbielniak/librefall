/*
 * lf-transmog-private.h - the collections window's preview, shared with the drawing of the weapon and the body
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps (G10, M21 U21.2).  The collections window previewed the picked
 * look on the paper doll only.  The preview is now held here, one stand-in
 * item (lf_transmog_new_look_item()) for one equipment slot at a time,
 * so the first-person weapon view and the Morrowind body ask the same
 * question the doll does.  Not installed, not introspected.
 */

#ifndef LF_TRANSMOG_PRIVATE_H
#define LF_TRANSMOG_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* previews @look_item in @slot (NULL or LF_EQUIP_SLOT_NONE: no preview); the item stays the window's */
void
lf_transmog_preview_set(
	LfEquipSlot  slot,
	LfItem      *look_item
);

/* the stand-in previewed in @slot, NULL when none is */
LfItem *
lf_transmog_preview_get(LfEquipSlot slot);

G_END_DECLS

#endif /* LF_TRANSMOG_PRIVATE_H */
