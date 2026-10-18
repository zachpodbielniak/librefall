/*
 * lf-party-frames.c - party frames and map pins of the player's online
 * group
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.3.  The layout and the hit test are plain arithmetic on
 * the screen size, so tests check them headless; only
 * lf_party_frames_draw() touches graylib.
 */

#include "librefall.h"

#include <string.h>
#include <graylib.h>

/* a party's frames: a column at the left edge */
#define PARTY_X      (10)
#define PARTY_WIDTH  (196)
#define PARTY_HEIGHT (58)
#define PARTY_GAP    (6)

/* a raid's frames: one column per subgroup */
#define RAID_WIDTH   (116)
#define RAID_HEIGHT  (30)
#define RAID_GAP     (3)

static void
frame_clear(gpointer data)
{
	LfPartyFrame *frame;

	frame = (LfPartyFrame *)data;
	g_clear_pointer(&frame->member, lf_party_member_unref);
}

GArray *
lf_party_frames_layout(
	LfOnlineParty *party,
	gint           screen_width,
	gint           screen_height
){
	g_autoptr(GPtrArray) members = NULL;
	LfOnlineClient *client;
	const gchar *self_account;
	GArray *frames;
	guint rows[LF_RAID_MAX_MEMBERS / LF_RAID_SUBGROUP_SIZE + 1];
	gint top;
	guint shown;
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_PARTY(party), NULL);

	frames = g_array_new(FALSE, TRUE, sizeof(LfPartyFrame));
	g_array_set_clear_func(frames, frame_clear);
	if (!lf_online_party_in_group(party))
		return frames;
	client = lf_online_party_get_client(party);
	self_account = client != NULL ? lf_online_client_get_account(client) : NULL;
	members = lf_online_party_get_members(party);
	memset(rows, 0, sizeof(rows));
	top = MAX(screen_height / 4, 40);
	shown = 0;

	for (i = 0; i < members->len; i++) {
		LfPartyMember *member;
		LfPartyFrame frame;

		member = (LfPartyMember *)g_ptr_array_index(members, i);
		if (g_strcmp0(member->account, self_account) == 0)
			continue;
		memset(&frame, 0, sizeof(frame));
		frame.member = lf_party_member_ref(member);
		if (lf_online_party_get_kind(party) == LF_PARTY_KIND_RAID) {
			guint column;

			/* subgroup N is column N; a member without one goes last */
			column = member->subgroup >= 1 && member->subgroup < G_N_ELEMENTS(rows)
			         ? member->subgroup - 1 : G_N_ELEMENTS(rows) - 1;
			frame.compact = TRUE;
			frame.width = RAID_WIDTH;
			frame.height = RAID_HEIGHT;
			frame.x = PARTY_X + (gint)column * (RAID_WIDTH + RAID_GAP);
			frame.y = MAX(screen_height / 5, 40) + (gint)rows[column] * (RAID_HEIGHT + RAID_GAP);
			rows[column]++;
		} else {
			frame.width = PARTY_WIDTH;
			frame.height = PARTY_HEIGHT;
			frame.x = PARTY_X;
			frame.y = top + (gint)shown * (PARTY_HEIGHT + PARTY_GAP);
		}
		/* never past the screen's right edge */
		if (frame.x + frame.width > screen_width)
			frame.x = MAX(0, screen_width - frame.width);
		g_array_append_val(frames, frame);
		shown++;
	}
	return frames;
}

const gchar *
lf_party_frames_hit(
	LfOnlineParty *party,
	gint           screen_width,
	gint           screen_height,
	gint           x,
	gint           y
){
	g_autoptr(GArray) frames = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_PARTY(party), NULL);

	frames = lf_party_frames_layout(party, screen_width, screen_height);
	for (i = 0; i < frames->len; i++) {
		LfPartyFrame *frame;

		frame = &g_array_index(frames, LfPartyFrame, i);
		if (x >= frame->x && x < frame->x + frame->width && y >= frame->y &&
		    y < frame->y + frame->height) {
			LfPartyMember *member;

			/* the view's own record outlives the layout */
			member = lf_online_party_get_member(party, frame->member->account);
			return member != NULL ? member->account : NULL;
		}
	}
	return NULL;
}

gboolean
lf_party_frames_click(
	LfOnlineParty *party,
	gint           screen_width,
	gint           screen_height,
	gint           x,
	gint           y
){
	const gchar *account;

	g_return_val_if_fail(LF_IS_ONLINE_PARTY(party), FALSE);

	account = lf_party_frames_hit(party, screen_width, screen_height, x, y);
	if (account == NULL)
		return FALSE;
	if (g_strcmp0(lf_online_party_get_target(party), account) == 0)
		lf_online_party_set_target(party, NULL);
	else
		lf_online_party_set_target(party, account);
	return TRUE;
}

gchar *
lf_party_frames_describe_zone(
	LfPartyMember *member,
	const gchar   *room
){
	LfOnlineSpaceKind kind;
	gint x;
	gint y;

	g_return_val_if_fail(member != NULL, NULL);

	if (!member->online)
		return g_strdup(LF_TR("offline"));
	if (member->room == NULL || member->room[0] == '\0' ||
	    !lf_online_room_key_parse(member->room, &kind, &x, &y))
		return g_strdup(LF_TR("travelling"));
	if (room != NULL && g_strcmp0(room, member->room) == 0)
		return g_strdup(LF_TR("here"));
	switch (kind) {
	case LF_ONLINE_SPACE_DUNGEON:
		return g_strdup_printf(LF_TR("dungeon %d,%d"), x, y);
	case LF_ONLINE_SPACE_INTERIOR:
		return x >= 0 ? g_strdup_printf(LF_TR("indoors %d,%d"), x, y) : g_strdup(LF_TR("indoors"));
	case LF_ONLINE_SPACE_EXTERIOR:
	default:
		return g_strdup_printf(LF_TR("outside %d,%d"), x, y);
	}
}

/* one bar of a frame: the share of @value in @max */
static void
draw_bar(
	gint            x,
	gint            y,
	gint            width,
	gint            height,
	guint           value,
	guint           max,
	const GrlColor *colour,
	const GrlColor *back
){
	gint filled;

	grl_draw_rectangle(x, y, width, height, back);
	filled = max > 0 ? (gint)((gdouble)width * (gdouble)MIN(value, max) / (gdouble)max) : 0;
	if (filled > 0)
		grl_draw_rectangle(x, y, filled, height, colour);
}

void
lf_party_frames_draw(
	LfOnlineParty *party,
	gint           screen_width,
	gint           screen_height,
	const gchar   *room
){
	g_autoptr(GArray) frames = NULL;
	g_autoptr(GrlColor) shade = NULL;
	g_autoptr(GrlColor) back = NULL;
	g_autoptr(GrlColor) health = NULL;
	g_autoptr(GrlColor) magicka = NULL;
	g_autoptr(GrlColor) fatigue = NULL;
	g_autoptr(GrlColor) text = NULL;
	g_autoptr(GrlColor) grey = NULL;
	g_autoptr(GrlColor) leader = NULL;
	g_autoptr(GrlColor) target = NULL;
	g_autoptr(GrlColor) yes = NULL;
	g_autoptr(GrlColor) no = NULL;
	guint i;

	g_return_if_fail(LF_IS_ONLINE_PARTY(party));

	frames = lf_party_frames_layout(party, screen_width, screen_height);
	if (frames->len == 0)
		return;
	shade = grl_color_new(0, 0, 0, 150);
	back = grl_color_new(40, 40, 40, 200);
	health = grl_color_new(200, 50, 40, 255);
	magicka = grl_color_new(60, 100, 220, 255);
	fatigue = grl_color_new(70, 170, 70, 255);
	text = grl_color_new(235, 230, 210, 255);
	grey = grl_color_new(140, 140, 140, 255);
	leader = grl_color_new(240, 200, 90, 255);
	target = grl_color_new(250, 250, 250, 255);
	yes = grl_color_new(120, 220, 120, 255);
	no = grl_color_new(230, 110, 100, 255);

	for (i = 0; i < frames->len; i++) {
		LfPartyFrame *frame;
		LfPartyMember *m;
		g_autofree gchar *line = NULL;
		const GrlColor *name_colour;

		frame = &g_array_index(frames, LfPartyFrame, i);
		m = frame->member;
		grl_draw_rectangle(frame->x, frame->y, frame->width, frame->height, shade);
		name_colour = !m->online ? grey
		              : g_strcmp0(lf_online_party_get_leader(party), m->account) == 0 ? leader : text;
		if (frame->compact) {
			grl_draw_text(m->display_name, frame->x + 4, frame->y + 3, 12, name_colour);
			draw_bar(frame->x + 4, frame->y + 18, frame->width - 8, 8, m->health, m->max_health,
			         m->online ? health : grey, back);
		} else {
			g_autofree gchar *zone = NULL;

			line = g_strdup_printf(LF_TR("%s  (level %u)"), m->display_name, m->level);
			grl_draw_text(line, frame->x + 6, frame->y + 4, 14, name_colour);
			draw_bar(frame->x + 6, frame->y + 21, frame->width - 12, 8, m->health, m->max_health,
			         m->online ? health : grey, back);
			draw_bar(frame->x + 6, frame->y + 31, frame->width - 12, 5, m->magicka, m->max_magicka,
			         m->online ? magicka : grey, back);
			draw_bar(frame->x + 6, frame->y + 38, frame->width - 12, 5, m->fatigue, m->max_fatigue,
			         m->online ? fatigue : grey, back);
			zone = lf_party_frames_describe_zone(m, room);
			grl_draw_text(zone, frame->x + 6, frame->y + 45, 11, grey);
		}
		/* the ready check's answers */
		if (lf_online_party_get_ready_check(party) != 0 && m->ready != LF_PARTY_READY_UNKNOWN)
			grl_draw_rectangle(frame->x + frame->width - 10, frame->y + 4, 6, 6,
			                   m->ready == LF_PARTY_READY_YES ? yes : no);
		if (g_strcmp0(lf_online_party_get_target(party), m->account) == 0)
			grl_draw_rectangle_lines(frame->x - 1, frame->y - 1, frame->width + 2, frame->height + 2,
			                         target);
	}
}

LfMapMarker *
lf_party_member_map_marker(
	LfPartyMember *member,
	const gchar   *room,
	const gfloat  *origin,
	const gchar   *space
){
	LfMapMarker *marker;
	LfOnlineSpaceKind kind;
	gint x;
	gint y;

	g_return_val_if_fail(member != NULL, NULL);

	if (!member->online || member->room == NULL ||
	    !lf_online_room_key_parse(member->room, &kind, &x, &y) || x < 0 || y < 0)
		return NULL;
	marker = lf_map_marker_new(LF_MAP_MARKER_PARTY, member->display_name);
	/* the world and region tabs: the centre of the member's pixel */
	lf_map_marker_set_map_point(marker, (gdouble)x + 0.5, (gdouble)y + 0.5);
	/* the town and dungeon tabs: only in the player's own room */
	if (room != NULL && origin != NULL && space != NULL && g_strcmp0(room, member->room) == 0) {
		gfloat at[3];

		at[0] = (gfloat)member->position[0] + origin[0];
		at[1] = (gfloat)member->position[1] + origin[1];
		at[2] = (gfloat)member->position[2] + origin[2];
		lf_map_marker_set_position(marker, space, at);
	}
	return marker;
}
