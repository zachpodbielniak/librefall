/*
 * lf-types.h - forward declarations for librefall types
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Lets headers name each other's types without include cycles.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TYPES_H
#define LF_TYPES_H

#include <glib-object.h>

G_BEGIN_DECLS

/* config/ */
typedef struct _LfConfig LfConfig;
typedef struct _LfConfigCompiler LfConfigCompiler;

/* hooks/ */
typedef struct _LfHookBus LfHookBus;
typedef struct _LfHookEvent LfHookEvent;

/* vfs/ */
typedef struct _LfInstall LfInstall;
typedef struct _LfInstallLocator LfInstallLocator;

/*
 * M2 spine types, declared early so headers that only pass pointers
 * (camera rig -> collision world, world -> session objects) need not
 * include each other.
 */

/* session/ */
typedef struct _LfSession LfSession;

/* world/ */
typedef struct _LfWorld LfWorld;
typedef struct _LfSceneObject LfSceneObject;
typedef struct _LfCollisionGeometry LfCollisionGeometry;

/* physics/ */
typedef struct _LfCollisionWorld LfCollisionWorld;
typedef struct _LfPlayerMotor LfPlayerMotor;

/* interact/ */
typedef struct _LfActivation LfActivation;
typedef struct _LfActionSystem LfActionSystem;

/* ui/ */
typedef struct _LfUiManager LfUiManager;
typedef struct _LfUiFrame LfUiFrame;
typedef struct _LfUiSkin LfUiSkin;

G_END_DECLS

#endif /* LF_TYPES_H */
