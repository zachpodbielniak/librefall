/*
 * lf-controller-private.h - LfController internals shared with the tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not scanned: it names libregnum's types, which stay out
 * of the public headers.
 */

#ifndef LF_CONTROLLER_PRIVATE_H
#define LF_CONTROLLER_PRIVATE_H

#include "librefall.h"
#include <libregnum.h>

G_BEGIN_DECLS

/* the libregnum monitor under an #LfController (tests set its Steam Deck host flag) */
LrgControllerMonitor *
lf_controller_get_monitor(LfController *self);

/* the libregnum family of one of ours (the enums agree value for value) */
#define LF_CONTROLLER_TO_LRG(family) ((LrgControllerFamily)(family))
#define LF_CONTROLLER_FROM_LRG(family) ((LfControllerFamily)(family))

G_END_DECLS

#endif /* LF_CONTROLLER_PRIVATE_H */
