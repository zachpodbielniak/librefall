/*
 * lf-automap-private.h - one include for the automap lane's headers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  The automap headers are public
 * (GIR-documented, guarded like every librefall header) but the lane
 * that wrote them may not edit src/librefall.h; until integration adds
 * them there (docs/design/lane-requests/automap.org), the library's own
 * sources, the tools and the tests include this file, which pulls in
 * librefall.h and then the automap headers as if from inside it.  Once
 * librefall.h includes them this file stays a harmless shortcut.
 */

#ifndef LF_AUTOMAP_PRIVATE_H
#define LF_AUTOMAP_PRIVATE_H

#include "librefall.h"

#ifndef LIBREFALL_INSIDE
#define LIBREFALL_INSIDE
#define LF_AUTOMAP_PRIVATE_SET_INSIDE
#endif

#include "automap/lf-automap-geometry.h"
#include "automap/lf-automap.h"
#include "automap/lf-automap-camera.h"
#include "automap/lf-exterior-automap.h"
#include "automap/lf-automap-renderer.h"
#include "ui/windows/automap/lf-ui-automap-view.h"
#include "ui/windows/automap/lf-ui-automap-window.h"
#include "ui/windows/automap/lf-ui-exterior-automap-window.h"

#ifdef LF_AUTOMAP_PRIVATE_SET_INSIDE
#undef LIBREFALL_INSIDE
#undef LF_AUTOMAP_PRIVATE_SET_INSIDE
#endif

#endif /* LF_AUTOMAP_PRIVATE_H */
