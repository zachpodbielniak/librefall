/*
 * lf-party-frames.h - party frames and map pins of the player's online
 * group
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.3.  What the HUD and the map show of the other members of
 * the player's party or raid group, independent of drawing where it can
 * be: which members get a frame and where it sits (a column of five for
 * a party, one column per subgroup for a raid), hit testing for click to
 * target, the zone line, and the #LfMapMarker of a member for the map.
 * See docs/online/parties.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PARTY_FRAMES_H
#define LF_PARTY_FRAMES_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-online-party.h"
#include "map/lf-map-model.h"

G_BEGIN_DECLS

/**
 * LfPartyFrame:
 * @member: the member it shows
 * @x: left edge, screen pixels
 * @y: top edge
 * @width: width
 * @height: height
 * @compact: a raid frame (name and health only)
 *
 * One frame of lf_party_frames_layout().
 */
typedef struct {
	LfPartyMember *member;
	gint           x;
	gint           y;
	gint           width;
	gint           height;
	gboolean       compact;
} LfPartyFrame;

/**
 * lf_party_frames_layout:
 * @party: the player's group view
 * @screen_width: the screen's width in pixels
 * @screen_height: the screen's height in pixels
 *
 * Where each other member's frame sits: in a party a column of frames
 * (name, level, health, magicka and fatigue bars, zone) at the left edge
 * from a quarter of the height down; in a raid one column of compact
 * frames per subgroup.  The player has no frame of its own.
 *
 * Returns: (transfer full) (element-type LfPartyFrame): the frames, in
 *   the group's order (empty outside a group); each holds a reference to
 *   its member
 */
GArray *
lf_party_frames_layout(
	LfOnlineParty *party,
	gint           screen_width,
	gint           screen_height
);

/**
 * lf_party_frames_hit:
 * @party: the player's group view
 * @screen_width: the screen's width
 * @screen_height: the screen's height
 * @x: a screen point
 * @y: a screen point
 *
 * Returns: (nullable): the account of the member whose frame holds the
 *   point, %NULL for none
 */
const gchar *
lf_party_frames_hit(
	LfOnlineParty *party,
	gint           screen_width,
	gint           screen_height,
	gint           x,
	gint           y
);

/**
 * lf_party_frames_click:
 * @party: the player's group view
 * @screen_width: the screen's width
 * @screen_height: the screen's height
 * @x: where the player clicked
 * @y: where the player clicked
 *
 * Click to target: a click on a frame targets its member
 * (lf_online_party_set_target()), a click on the targeted frame clears
 * the target.
 *
 * Returns: %TRUE when the click was on a frame
 */
gboolean
lf_party_frames_click(
	LfOnlineParty *party,
	gint           screen_width,
	gint           screen_height,
	gint           x,
	gint           y
);

/**
 * lf_party_frames_describe_zone:
 * @member: a member
 * @room: (nullable): the room the player is in
 *
 * The zone line of a frame: "offline", "here" (the player's room), or
 * the member's space and map pixel ("outside 12,34", "dungeon 12,34",
 * "indoors 12,34").
 *
 * Returns: (transfer full): the words
 */
gchar *
lf_party_frames_describe_zone(
	LfPartyMember *member,
	const gchar   *room
);

/**
 * lf_party_frames_draw:
 * @party: the player's group view
 * @screen_width: the screen's width
 * @screen_height: the screen's height
 * @room: (nullable): the room the player is in
 *
 * Draws the frames (in a frame's draw, with graylib).  The targeted
 * member's frame is outlined; offline members are greyed; during a ready
 * check each frame shows its member's answer.
 */
void
lf_party_frames_draw(
	LfOnlineParty *party,
	gint           screen_width,
	gint           screen_height,
	const gchar   *room
);

/**
 * lf_party_member_map_marker:
 * @member: a member
 * @room: (nullable): the room the player is in
 * @origin: (nullable) (array fixed-size=3): the engine position of the
 *   player's room's frame (the pixel's scene origin outside, zero
 *   inside), when known
 * @space: (nullable): the player's space key (lf_world_get_space_key())
 *
 * The member's pin on the map (%LF_MAP_MARKER_PARTY, labelled with the
 * display name): on the world and region tabs at the centre of the
 * member's map pixel; when the member is in the player's room and
 * @origin and @space are given, also at its position on the town and
 * dungeon tabs.
 *
 * Returns: (transfer full) (nullable): the marker, %NULL for a member
 *   offline or nowhere
 */
LfMapMarker *
lf_party_member_map_marker(
	LfPartyMember *member,
	const gchar   *room,
	const gfloat  *origin,
	const gchar   *space
);

/**
 * lf_party_frames_set_placement:
 * @party: the player's group view
 * @x: the frames' left edge, pixels
 * @y: their top edge, pixels
 * @scale: their size against the base design (0 drops the placement:
 *   the left edge from a quarter of the height down, as before)
 * @max_height: pixels below @y they may fill; frames past it are left out
 *
 * Where the HUD layout put the frames ("party-frames"): the layout, the
 * hit test and the drawing use it from now on.
 */
void
lf_party_frames_set_placement(
	LfOnlineParty *party,
	gint           x,
	gint           y,
	gfloat         scale,
	gint           max_height
);

/**
 * lf_party_frames_measure:
 * @party: the player's group view
 * @scale: the size against the base design
 * @width: (out): what the frames need, pixels
 * @height: (out): what they need, pixels
 * @min_height: (out): one frame's height (fewer frames when space is short)
 *
 * All zero outside a group.
 */
void
lf_party_frames_measure(
	LfOnlineParty *party,
	gfloat         scale,
	gint          *width,
	gint          *height,
	gint          *min_height
);

G_END_DECLS

#endif /* LF_PARTY_FRAMES_H */
