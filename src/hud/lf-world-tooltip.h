/*
 * lf-world-tooltip.h - what the crosshair rests on, named
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  The behaviour of jefetienne's World Tooltips mod for
 * Daggerfall Unity (MIT; re-derived from its description, no code
 * ported, see docs/licenses.org): looking at a person, a foe, a body, a
 * loot pile, a door, a building or a lever shows its name and what
 * activating it would do.  See docs/ui/hud-pieces.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WORLD_TOOLTIP_H
#define LF_WORLD_TOOLTIP_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "session/lf-session.h"

G_BEGIN_DECLS

/**
 * LF_WORLD_TOOLTIP_DISTANCE:
 *
 * How far, engine units, a tooltip names things (beyond the reach of
 * activation, which lf_world_tooltip_resolve() reports separately).
 */
#define LF_WORLD_TOOLTIP_DISTANCE (8.0f)

#define LF_TYPE_WORLD_TOOLTIP (lf_world_tooltip_get_type())

/**
 * LfWorldTooltip:
 * @kind: what it describes
 * @title: the name ("Brisienna", "The Rusty Relic", "Rat", "Door")
 * @action: (nullable): what activating does in the current mode
 *   ("Talk", "Pickpocket", "Open", "Enter", "Search", "Use", "Climb",
 *   "Examine"), %NULL when activating does nothing (a living foe)
 * @detail: (nullable): a second line ("Locked", "Closed", "Empty",
 *   "3 items", "Level 4")
 * @load_id: the person's, foe's, container's or scene object's load id,
 *   0 for none (a ladder)
 * @distance: engine units from the eye
 * @in_reach: activating would reach it from here
 * @position: (array fixed-size=3): the point looked at
 *
 * One world tooltip.  A boxed type.
 */
typedef struct {
	LfWorldTooltipKind  kind;
	gchar              *title;
	gchar              *action;
	gchar              *detail;
	guint64             load_id;
	gfloat              distance;
	gboolean            in_reach;
	gfloat              position[3];
} LfWorldTooltip;

GType
lf_world_tooltip_get_type(void) G_GNUC_CONST;

/**
 * lf_world_tooltip_new:
 * @kind: what it describes
 * @title: the name
 *
 * Returns: (transfer full): a tooltip without action or detail
 */
LfWorldTooltip *
lf_world_tooltip_new(
	LfWorldTooltipKind  kind,
	const gchar        *title
);

/**
 * lf_world_tooltip_copy:
 * @tooltip: a tooltip
 *
 * Returns: (transfer full): a copy
 */
LfWorldTooltip *
lf_world_tooltip_copy(const LfWorldTooltip *tooltip);

/**
 * lf_world_tooltip_free:
 * @tooltip: (transfer full) (nullable): a tooltip
 */
void
lf_world_tooltip_free(LfWorldTooltip *tooltip);

/**
 * lf_world_tooltip_same_target:
 * @a: (nullable): a tooltip
 * @b: (nullable): another
 *
 * Returns: %TRUE when both describe the same thing with the same texts
 *   (the distance may differ); two %NULL are the same
 */
gboolean
lf_world_tooltip_same_target(
	const LfWorldTooltip *a,
	const LfWorldTooltip *b
);

/**
 * lf_world_tooltip_resolve:
 * @session: the session
 * @eye: (array fixed-size=3): the ray's origin (lf_session_get_player_ray())
 * @direction: (array fixed-size=3): its direction
 * @mode: the activation mode the action is named for
 *
 * What is under the crosshair: the nearest within
 * %LF_WORLD_TOOLTIP_DISTANCE of a container (loot pile, body), a person,
 * a living foe and what lf_activation_probe() aims at (doors, building
 * doors, the way out, a dungeon's entrance, levers, ladders), each only
 * when no wall stands nearer.  The texts follow the mode as Daggerfall's
 * activation does: steal pickpockets people and picks locks, info
 * examines, grab and talk talk to people; locked doors and closed
 * buildings say so.  No hook runs (#LfHud runs %LF_HOOK_WORLD_TOOLTIP).
 *
 * Returns: (transfer full) (nullable): the tooltip, %NULL when the
 *   crosshair rests on nothing nameable
 */
LfWorldTooltip *
lf_world_tooltip_resolve(
	LfSession        *session,
	const gfloat     *eye,
	const gfloat     *direction,
	LfActivationMode  mode
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfWorldTooltip, lf_world_tooltip_free)

G_END_DECLS

#endif /* LF_WORLD_TOOLTIP_H */
