/*
 * lf-staff-npcs.c - the people who stand for a business's staff
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The gaps unit (G2).  A business's hires (LfStaffMember) were numbers
 * only; these helpers make each one a person in the business's building:
 * a static LfNpc with a townsperson's billboard (the city watch's for a
 * guard), its name and a talk service, standing round the shopkeeper (or
 * where the player came in).  The offline estate places them when the
 * player enters the property (lf-estate.c); online the realm publishes
 * the staff of its businesses as non-combatant entities and every
 * client stands the same people from the packed look
 * (lf-server-estate.c, lf-world-game.c).  See docs/estate/businesses.org.
 */

#include "librefall.h"
#include "estate/lf-estate-private.h"
#include "entity/lf-npc-private.h"

#include <math.h>
#include <string.h>

/* the look's fields: role (bits 0 .. 3), female (4), Redguard (5),
 * outfit variant (8 .. 11), face variant (12 .. 19) */
#define LOOK_ROLE_MASK     (0xfu)
#define LOOK_FEMALE        (1u << 4)
#define LOOK_REDGUARD      (1u << 5)
#define LOOK_OUTFIT_SHIFT  (8)
#define LOOK_FACE_SHIFT    (12)

/* spots round the anchor: the first ring's radius, each further one's step */
#define SPOT_RADIUS (1.4f)
#define SPOT_STEP   (0.9f)
#define SPOT_TRIES  (24u)

guint32
lf_staff_npc_pack_look(
	LfStaffRole  role,
	const gchar *name,
	gboolean     redguard
){
	guint32 hash;
	guint32 look;

	/* a stable look from the name: the same hire looks the same everywhere */
	hash = g_str_hash(name != NULL ? name : "");
	look = (guint32)role & LOOK_ROLE_MASK;
	if (role != LF_STAFF_ROLE_GUARD && (hash & 1u) != 0)
		look |= LOOK_FEMALE;
	if (redguard)
		look |= LOOK_REDGUARD;
	look |= ((hash >> 1) % LF_NPC_OUTFIT_VARIANTS) << LOOK_OUTFIT_SHIFT;
	look |= ((hash >> 5) % LF_NPC_FACE_VARIANTS) << LOOK_FACE_SHIFT;
	return look;
}

LfStaffRole
lf_staff_npc_look_role(guint32 look)
{
	guint32 role;

	role = look & LOOK_ROLE_MASK;
	return role <= (guint32)LF_STAFF_ROLE_ACCOUNTANT ? (LfStaffRole)role : LF_STAFF_ROLE_CLERK;
}

LfNpc *
lf_staff_npc_new(
	guint64       load_id,
	const gchar  *name,
	guint32       look,
	const gfloat *position
){
	LfMobileGender gender;
	LfStaffRole role;
	LfRace race;
	gboolean guard;
	gint outfit;
	gint face;
	LfNpc *npc;

	role = lf_staff_npc_look_role(look);
	guard = role == LF_STAFF_ROLE_GUARD;
	gender = (look & LOOK_FEMALE) != 0 ? LF_MOBILE_GENDER_FEMALE : LF_MOBILE_GENDER_MALE;
	race = (look & LOOK_REDGUARD) != 0 ? LF_RACE_REDGUARD : LF_RACE_BRETON;
	outfit = (gint)((look >> LOOK_OUTFIT_SHIFT) & 0xfu) % LF_NPC_OUTFIT_VARIANTS;
	face = (gint)((look >> LOOK_FACE_SHIFT) & 0xffu) % LF_NPC_FACE_VARIANTS;

	npc = lf_npc_new(LF_NPC_KIND_STATIC, load_id);
	/* a townsperson's billboard (record 0: standing, facing the viewer);
	 * a guard wears the watch's */
	lf_npc_set_appearance(npc, race, gender, lf_npc_mobile_archive(race, gender, guard ? 0 : outfit, guard), 0,
	                      lf_npc_mobile_face(race, gender, outfit, face));
	lf_npc_set_name(npc, name != NULL && name[0] != '\0' ? name : "Clerk");
	lf_npc_set_service(npc, LF_NPC_SERVICE_TALK);
	if (position != NULL)
		lf_npc_set_position(npc, position);
	return npc;
}

/* whether the straight line from @a to @b (both lifted to the chest) is clear */
static gboolean
clear_between(
	LfCollisionWorld *collision,
	const gfloat     *a,
	const gfloat     *b
){
	gfloat from[3];
	gfloat direction[3];
	gfloat length;
	guint k;

	for (k = 0; k < 3; k++) {
		from[k] = a[k];
		direction[k] = b[k] - a[k];
	}
	from[1] += 1.0f;
	length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	if (length < 1e-4f)
		return TRUE;
	for (k = 0; k < 3; k++)
		direction[k] /= length;
	/* a little beyond the spot: a person needs room, not a wall at the nose */
	return !lf_collision_world_raycast(collision, from, direction, length + 0.4f, NULL);
}

gboolean
lf_staff_npc_spot(
	LfCollisionWorld *collision,
	const gfloat     *anchor,
	guint             index,
	gfloat           *out
){
	guint n;
	guint tries;

	g_return_val_if_fail(anchor != NULL && out != NULL, FALSE);

	/*
	 * The index-th free spot on rings round the anchor (golden angle
	 * steps): on a floor within half a metre of the anchor's and with a
	 * clear line from it.  Without collision the plain ring spot.  Spots
	 * taken by earlier indices are skipped by counting.
	 */
	n = 0;
	for (tries = 0; tries < SPOT_TRIES * (index + 1u); tries++) {
		gfloat angle;
		gfloat radius;
		gfloat spot[3];
		gfloat probe[3];
		gfloat ground;

		angle = (gfloat)tries * 2.39996f;
		radius = SPOT_RADIUS + SPOT_STEP * (gfloat)(tries / 6u);
		spot[0] = anchor[0] + sinf(angle) * radius;
		spot[1] = anchor[1];
		spot[2] = anchor[2] + cosf(angle) * radius;
		if (collision != NULL) {
			memcpy(probe, spot, sizeof(probe));
			probe[1] += 0.5f;
			if (!lf_collision_world_probe_ground(collision, probe, 1.0f, &ground) ||
			    fabsf(ground - anchor[1]) > 0.5f)
				continue;
			spot[1] = ground;
			if (!clear_between(collision, anchor, spot))
				continue;
		}
		if (n == index) {
			memcpy(out, spot, sizeof(spot));
			return TRUE;
		}
		n++;
	}
	return FALSE;
}
