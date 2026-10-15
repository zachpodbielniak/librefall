/*
 * lf-ambience-private.h - LfAmbience helpers for tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed, not scanned for GIR.
 */

#ifndef LF_AMBIENCE_PRIVATE_H
#define LF_AMBIENCE_PRIVATE_H

#include <glib.h>

G_BEGIN_DECLS

/*
 * lf_ambience_clip_is_ambient:
 * Whether @clip (a DAGGER.SND clip) is one LfAmbience plays from any
 * of its presets or the graveyard calls.  Tests that count the sounds
 * of their own actions skip these, since the ambience plays at random
 * times while the session ticks.
 */
gboolean
lf_ambience_clip_is_ambient(gint clip);

G_END_DECLS

#endif /* LF_AMBIENCE_PRIVATE_H */
