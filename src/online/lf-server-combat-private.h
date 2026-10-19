/*
 * lf-server-combat-private.h - the pieces of the server's combat that
 * need no world state (M17, U17.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LfServerWorld runs the realm's rooms; these helpers build what its
 * combat stands on: a room's walk and sight mesh (LrgNavLevel) from a
 * plan's geometry and door boxes, the classic bodies the formulas take
 * (LfEnemy for a foe of the catalog, an LfServerBody for a realm
 * character), bows and arrows, and the realm's own spells for bots.
 * See docs/online/combat.org.
 */

#ifndef LF_SERVER_COMBAT_PRIVATE_H
#define LF_SERVER_COMBAT_PRIVATE_H

#include <glib-object.h>
#include <libregnum.h>

/* included after <librefall.h> (its types: LfEnemy, LfItem ...) */

G_BEGIN_DECLS

/* the most triangles a plan's geometry may carry (36 bytes each) */
#define LF_SERVER_COMBAT_MAX_TRIANGLES (2000000u)

/* a level smaller than this bakes at once; larger ones on a worker */
#define LF_SERVER_COMBAT_SYNC_BAKE_TRIANGLES (20000u)

/* a door without a box: half extents around its position, its height */
#define LF_SERVER_COMBAT_DOOR_HALF   (0.6)
#define LF_SERVER_COMBAT_DOOR_HEIGHT (2.2)

/* eye and chest above the feet (sight lines and missiles) */
#define LF_SERVER_COMBAT_EYE   (1.5)
#define LF_SERVER_COMBAT_CHEST (0.9)

/* how far a target may move from where a missile was aimed and still be
 * struck, world units (the arrow's sphere and the body's) */
#define LF_SERVER_COMBAT_HIT_RADIUS (1.2)

/* missile speeds, world units per second (DFU arrows; spell missiles) */
#define LF_SERVER_COMBAT_ARROW_SPEED (35.0)
#define LF_SERVER_COMBAT_SPELL_SPEED (25.0)

/* the radius of area spells (DFU: 4 m around the caster or the impact) */
#define LF_SERVER_COMBAT_AREA_RADIUS (4.0)

/* how often a walking foe asks for a new path, seconds */
#define LF_SERVER_COMBAT_REPATH (0.75)

/* the realm's offensive spell for bots that cast (a fire bolt) */
#define LF_SERVER_COMBAT_BOT_SPELL \
	"target-at-range;fire;Damage-Health:1,0,1,0,0,1,4,8,1,2,2"

/* whether a plan carries geometry at all */
gboolean
lf_server_combat_plan_has_geometry(GVariant *plan);

/* checks a plan's "geometry" (ay, a multiple of 36 bytes, finite) */
gboolean
lf_server_combat_check_geometry(
	GVariant  *plan,
	GError   **error
);

/* the box of a plan's door (its "box", or the default around @pos) */
void
lf_server_combat_door_box(
	GVariant      *entry,
	const gdouble *pos,
	gfloat        *min,
	gfloat        *max
);

/* the gaps unit (G2): the most ladders or water volumes a plan carries */
#define LF_SERVER_COMBAT_MAX_LADDERS (2048u)
#define LF_SERVER_COMBAT_MAX_WATER   (2048u)

/* how fast walkers climb a ladder and swim, as a share of their speed */
#define LF_SERVER_COMBAT_CLIMB_FACTOR (0.5)
#define LF_SERVER_COMBAT_SWIM_FACTOR  (0.6)

/* checks a plan's "ladders" (aa{sv}: foot and top (ddd), the top above
 * the foot) and "water" (aa{sv}: box (dddddd), not empty); finite,
 * within the limits; both optional */
gboolean
lf_server_combat_check_terrain(
	GVariant  *plan,
	GError   **error
);

/* the speed factor of a walker on the leg @from .. @to of @level: a
 * ladder leg is climbed, water swum, the rest walked (1); 1 without a
 * level */
gdouble
lf_server_combat_leg_factor(
	LrgNavLevel  *level,
	const gfloat *from,
	const gfloat *to
);

/* a level with the plan's geometry, doors (states from the plan),
 * ladders and water, not baked; NULL for a plan without geometry */
LrgNavLevel *
lf_server_combat_level_new(GVariant *plan);

/* the door state a level takes for a door: open, closed, locked (a
 * classic lock level a pick or a bash may open) or sealed (magically
 * held, LF_ACTION_DOOR_MAGIC_LOCK and up) */
LrgNavDoorState
lf_server_combat_door_state(
	gboolean open,
	guint    lock
);

/* a foe's classic body: an LfEnemy of @catalog with the plan's level and
 * health, its career and armour; NULL when the catalog does not know
 * @mobile */
LfEnemy *
lf_server_combat_new_foe_body(
	LfEnemyCatalog *catalog,
	gint            mobile,
	guint           level,
	guint           max_health,
	LfRandom       *random
);

/* a plain iron long bow (an archer foe's), NULL without templates */
LfItem *
lf_server_combat_new_bow(
	LfItemTemplateTable *templates,
	LfRandom            *random
);

/* @count arrows, NULL without templates */
LfItem *
lf_server_combat_new_arrows(
	LfItemTemplateTable *templates,
	guint                count,
	LfRandom            *random
);

/* whether @item is a bow / arrows (by template) */
gboolean
lf_server_combat_item_is_bow(LfItem *item);

gboolean
lf_server_combat_item_is_arrow(LfItem *item);

/* an item from a realm item's stored state, NULL when it does not parse */
LfItem *
lf_server_combat_item_from_state(
	LfItemTemplateTable *templates,
	GBytes              *state
);

/* the stored state of @item (for a realm item) */
GBytes *
lf_server_combat_item_state(LfItem *item);

/* the 3D distance of two points */
gdouble
lf_server_combat_distance(
	const gdouble *a,
	const gdouble *b
);

G_END_DECLS

#endif /* LF_SERVER_COMBAT_PRIVATE_H */
