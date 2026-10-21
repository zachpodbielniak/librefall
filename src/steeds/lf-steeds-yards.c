/*
 * lf-steeds-yards.c - the merchant yards: a stable and a wagon yard
 * beside every town's tavern, laid into the world data, and their trade
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 unit U10.3 (docs/steeds/yards.org).  The yards are block-level
 * flats of Daggerfall's own art (a horse beside a haystack, a signpost
 * beside a log pile) placed on open ground next to the block's tavern
 * through the M9 world-data layer (LfWorldData), so every town using the
 * block has them and a mod's own override of the block wins.  Nothing
 * is ported; the prices and rules are ours.
 */

#include "librefall.h"
#include "steeds/lf-steeds-private.h"
#include "formats/lf-block-private.h"
#include "economy/lf-economy-private.h"

#include <math.h>
#include <string.h>

/* the posts' flats (TEXTURE.201 animals, TEXTURE.212 outdoor) */
#define ARCHIVE_ANIMALS  (201)
#define RECORD_HORSE     (0)
#define ARCHIVE_OUTDOOR  (212)
#define RECORD_HAYSTACK  (1)
#define RECORD_SIGNPOST  (5)
#define RECORD_LOGS      (11)

/* the automap: 64 x 64 cells of 64 Daggerfall units, north row first */
#define CELLS            (64)
#define CELL_UNITS       (64)
#define CLEAR_RADIUS     (2)        /* a 5 x 5 square of open ground */
#define YARD_GAP_CELLS   (6)        /* the wagon yard a few paces on */
#define GROUND_FLAT      (0xfb)     /* the automap byte of ground flats */

/* a yard's two flats lie this far apart (units); the finder allows more */
#define PROP_OFFSET      (1.2f * CELL_UNITS)
#define PAIR_REACH       (4.0f)

/* the yards' fees */
#define FEED_PRICE       (25)
#define STABLE_PRICE     (20)
#define YARD_STEED_REACH (25.0f)

/* ================================================================== */
/* Laying the yards into blocks                                       */
/* ================================================================== */

/* every cell of the square around (@x, @y) is open ground */
static gboolean
cell_clear(
	const guint8 *automap,
	gint          x,
	gint          y
){
	gint dx;
	gint dy;

	for (dy = -CLEAR_RADIUS; dy <= CLEAR_RADIUS; dy++) {
		for (dx = -CLEAR_RADIUS; dx <= CLEAR_RADIUS; dx++) {
			gint cx;
			gint cy;

			cx = x + dx;
			cy = y + dy;
			if (cx < 0 || cy < 0 || cx >= CELLS || cy >= CELLS || automap[cy * CELLS + cx] != 0)
				return FALSE;
		}
	}
	return TRUE;
}

/* the clear cell nearest (@x, @y) at least @gap cells from (@ax, @ay) */
static gboolean
nearest_clear(
	const guint8 *automap,
	gint          x,
	gint          y,
	gint          ax,
	gint          ay,
	gint          gap,
	gint         *out_x,
	gint         *out_y
){
	gint best;
	gint cx;
	gint cy;

	best = G_MAXINT;
	for (cy = CLEAR_RADIUS; cy < CELLS - CLEAR_RADIUS; cy++) {
		for (cx = CLEAR_RADIUS; cx < CELLS - CLEAR_RADIUS - 2; cx++) {
			gint d;

			if (gap > 0 && (cx - ax) * (cx - ax) + (cy - ay) * (cy - ay) < gap * gap)
				continue;
			d = (cx - x) * (cx - x) + (cy - y) * (cy - y);
			if (d >= best || !cell_clear(automap, cx, cy) || !cell_clear(automap, cx + 2, cy))
				continue;
			best = d;
			*out_x = cx;
			*out_y = cy;
		}
	}
	return best != G_MAXINT;
}

/* a block-level flat at the centre of automap cell (@x, @y) */
static void
add_flat(
	LfRmbBlock *block,
	gint        x,
	gint        y,
	gfloat      shift,
	guint       archive,
	guint       record
){
	LfRmbFlatRecord flat;

	memset(&flat, 0, sizeof(flat));
	flat.x_pos = (gint32)(((gfloat)x + 0.5f) * CELL_UNITS + shift);
	flat.y_pos = -4;
	/* block flats count Z down from the block's north edge */
	flat.z_pos = (gint32)(-((gfloat)y + 0.5f) * CELL_UNITS);
	flat.texture_archive = (gint)archive;
	flat.texture_record = (gint)record;
	flat.texture_bitfield = (guint16)((archive << 7) | (record & 0x7f));
	g_array_append_val(block->misc_flats, flat);
	block->num_misc_flat_object_records = (guint16)MIN(block->misc_flats->len, (guint)LF_RMB_MAX_RECORDS);
	/* the cells are taken: the town's walkers go round them */
	block->automap[y * CELLS + x] = GROUND_FLAT;
}

LfRmbBlock *
lf_steed_yards_lay_out(LfRmbBlock *block)
{
	const LfRmbSubRecord *subs;
	const LfRmbBuildingData *data;
	const guint8 *automap;
	LfRmbBlock *out;
	guint n_subs;
	guint n_data;
	guint n_automap;
	guint s;
	gint tavern_x;
	gint tavern_y;
	gint stable_x;
	gint stable_y;
	gint yard_x;
	gint yard_y;

	g_return_val_if_fail(block != NULL, NULL);

	subs = lf_rmb_block_get_subrecords(block, &n_subs);
	data = lf_rmb_block_get_building_data(block, &n_data);
	automap = lf_rmb_block_get_automap(block, &n_automap);
	if (subs == NULL || data == NULL || automap == NULL || n_automap < CELLS * CELLS ||
	    block->misc_flats == NULL)
		return NULL;

	/* --- the first tavern --- */
	for (s = 0; s < n_subs && s < n_data; s++)
		if (data[s].building_type == LF_BUILDING_TYPE_TAVERN)
			break;
	if (s >= n_subs || s >= n_data)
		return NULL;
	tavern_x = CLAMP(subs[s].x_pos / CELL_UNITS, 0, CELLS - 1);
	tavern_y = CLAMP(subs[s].z_pos / CELL_UNITS, 0, CELLS - 1);

	/* --- the open ground beside it --- */
	if (!nearest_clear(automap, tavern_x, tavern_y, 0, 0, 0, &stable_x, &stable_y) ||
	    !nearest_clear(automap, stable_x, stable_y, stable_x, stable_y, YARD_GAP_CELLS, &yard_x, &yard_y))
		return NULL;

	out = lf_rmb_block_copy(block, NULL);
	add_flat(out, stable_x, stable_y, 0.0f, ARCHIVE_ANIMALS, RECORD_HORSE);
	add_flat(out, stable_x + 1, stable_y, PROP_OFFSET - CELL_UNITS, ARCHIVE_OUTDOOR, RECORD_HAYSTACK);
	add_flat(out, yard_x, yard_y, 0.0f, ARCHIVE_OUTDOOR, RECORD_SIGNPOST);
	add_flat(out, yard_x + 1, yard_y, PROP_OFFSET - CELL_UNITS, ARCHIVE_OUTDOOR, RECORD_LOGS);
	return out;
}

guint
lf_steed_yards_register(
	LfWorldData  *world_data,
	LfBlocksFile *blocks
){
	guint placed;
	guint count;
	guint i;

	g_return_val_if_fail(world_data != NULL, 0);
	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), 0);

	/* the classic (or a mod's) blocks underneath, not our last yards */
	lf_world_data_remove_owner(world_data, LF_STEED_YARDS_OWNER);
	placed = 0;
	count = lf_blocks_file_get_count(blocks);
	for (i = 0; i < count; i++) {
		g_autoptr(LfRmbBlock) block = NULL;
		g_autoptr(LfRmbBlock) yards = NULL;

		if (lf_blocks_file_get_block_type(blocks, i) != LF_BLOCK_TYPE_RMB)
			continue;
		block = lf_blocks_file_get_rmb(blocks, i, NULL);
		if (block == NULL)
			continue;
		yards = lf_steed_yards_lay_out(block);
		if (yards == NULL)
			continue;
		lf_world_data_add_rmb_block(world_data, yards, LF_STEED_YARDS_OWNER, 0);
		placed++;
	}
	return placed;
}

gboolean
lf_steed_yards_find_in_scene(
	LfScene         *scene,
	const gfloat    *origin,
	const gfloat    *feet,
	gfloat           reach,
	LfSteedYardKind *out_kind,
	gfloat          *out_position
){
	g_autoptr(GArray) posts = NULL;
	g_autoptr(GArray) props = NULL;
	gfloat best;
	gboolean found;
	guint n;
	guint i;
	guint j;

	g_return_val_if_fail(LF_IS_SCENE(scene), FALSE);
	g_return_val_if_fail(origin != NULL && feet != NULL, FALSE);

	/* posts: x, y, z, kind; props: x, y, z, kind */
	posts = g_array_new(FALSE, FALSE, sizeof(gfloat));
	props = g_array_new(FALSE, FALSE, sizeof(gfloat));
	n = lf_scene_get_flat_count(scene);
	for (i = 0; i < n; i++) {
		guint archive;
		guint record;
		gfloat where[4];
		GArray *into;

		if (!lf_scene_get_flat(scene, i, &archive, &record, where))
			continue;
		into = NULL;
		if (archive == ARCHIVE_ANIMALS && record == RECORD_HORSE) {
			into = posts;
			where[3] = (gfloat)LF_STEED_YARD_STABLE;
		} else if (archive == ARCHIVE_OUTDOOR && record == RECORD_SIGNPOST) {
			into = posts;
			where[3] = (gfloat)LF_STEED_YARD_WAGON;
		} else if (archive == ARCHIVE_OUTDOOR && record == RECORD_HAYSTACK) {
			into = props;
			where[3] = (gfloat)LF_STEED_YARD_STABLE;
		} else if (archive == ARCHIVE_OUTDOOR && record == RECORD_LOGS) {
			into = props;
			where[3] = (gfloat)LF_STEED_YARD_WAGON;
		}
		if (into == NULL)
			continue;
		where[0] += origin[0];
		where[1] += origin[1];
		where[2] += origin[2];
		g_array_append_vals(into, where, 4);
	}

	/* a post with its prop beside it is a yard */
	found = FALSE;
	best = reach * reach;
	for (i = 0; i + 3 < posts->len; i += 4) {
		const gfloat *post;
		gboolean paired;
		gfloat d;

		post = &g_array_index(posts, gfloat, i);
		paired = FALSE;
		for (j = 0; j + 3 < props->len && !paired; j += 4) {
			const gfloat *prop;
			gfloat px;
			gfloat pz;

			prop = &g_array_index(props, gfloat, j);
			px = prop[0] - post[0];
			pz = prop[2] - post[2];
			paired = prop[3] == post[3] && px * px + pz * pz <= PAIR_REACH * PAIR_REACH;
		}
		if (!paired)
			continue;
		d = (post[0] - feet[0]) * (post[0] - feet[0]) + (post[2] - feet[2]) * (post[2] - feet[2]);
		if (d > best)
			continue;
		best = d;
		found = TRUE;
		if (out_kind != NULL)
			*out_kind = (LfSteedYardKind)(gint)post[3];
		if (out_position != NULL)
			memcpy(out_position, post, 3 * sizeof(gfloat));
	}
	return found;
}

/* ================================================================== */
/* The yards of the running game                                      */
/* ================================================================== */

void
lf_steeds_yards_update(LfSteeds *self)
{
	LfWorld *world;
	LfBlocksFile *blocks;
	LfWorldData *world_data;
	gboolean want;
	gboolean yards;

	if (self->session == NULL || (world = lf_session_get_world(self->session)) == NULL)
		return;
	blocks = lf_world_get_blocks(world);
	world_data = blocks != NULL ? lf_blocks_file_get_world_data(blocks) : NULL;
	if (world_data == NULL)
		return;
	yards = FALSE;
	if (self->config != NULL)
		g_object_get(self->config, "steeds-yards", &yards, NULL);
	want = lf_steeds_is_enabled(self) && yards;
	if (want && !self->yards_placed) {
		guint placed;

		placed = lf_steed_yards_register(world_data, blocks);
		self->yards_placed = TRUE;
		g_debug("steeds: merchant yards in %u town blocks", placed);
	} else if (!want && self->yards_placed) {
		lf_world_data_remove_owner(world_data, LF_STEED_YARDS_OWNER);
		self->yards_placed = FALSE;
	}
}

gboolean
lf_steeds_find_yard(
	LfSteeds        *self,
	LfSteedYardKind *out_kind
){
	LfOverworld *overworld;
	LfScene *scene;
	gfloat feet[3];
	gfloat origin[3];
	gint map_x;
	gint map_y;

	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);

	if (!lf_steeds_is_enabled(self) || !lf_steeds_player_outside(self, feet))
		return FALSE;
	overworld = lf_world_get_overworld(lf_session_get_world(self->session));
	if (overworld == NULL)
		return FALSE;
	lf_overworld_get_current_map_pixel(overworld, &map_x, &map_y);
	scene = lf_overworld_get_pixel_scene(overworld, map_x, map_y);
	if (scene == NULL || !lf_overworld_get_pixel_scene_origin(overworld, map_x, map_y, origin))
		return FALSE;
	return lf_steed_yards_find_in_scene(scene, origin, feet, LF_STEED_YARD_REACH, out_kind, NULL);
}

/* the wagon (or none) the player activated: a caravan's side */
static gboolean
looks_at_caravan(LfSteeds *self)
{
	LfSteed *wagon;
	gfloat eye[3];
	gfloat dir[3];
	gfloat where[3];
	gfloat to[3];
	gfloat along;
	gfloat off;

	wagon = lf_steeds_find(self, self->active_wagon);
	if (wagon == NULL || !lf_wagon_size_has_caravan(wagon->size) ||
	    wagon->state == LF_STEED_STATE_RIDDEN || !lf_steeds_resolve(self, wagon, where) ||
	    !lf_session_get_player_ray(self->session, eye, dir))
		return FALSE;
	/* the wagon's body: a column 1.5 units round its middle */
	to[0] = where[0] - eye[0];
	to[1] = where[1] + 1.2f - eye[1];
	to[2] = where[2] - eye[2];
	along = to[0] * dir[0] + to[1] * dir[1] + to[2] * dir[2];
	if (along < 0.0f || along > LF_STEED_REACH * 0.6f)
		return FALSE;
	off = (to[0] - dir[0] * along) * (to[0] - dir[0] * along) +
	      (to[2] - dir[2] * along) * (to[2] - dir[2] * along);
	return off <= 1.5f * 1.5f;
}

gboolean
lf_steeds_yards_activate(
	LfSteeds    *self,
	LfHookEvent *event
){
	g_autoptr(GError) error = NULL;
	LfSteedYardKind kind;

	(void)event;
	if (!lf_steeds_player_outside(self, NULL))
		return FALSE;
	if (looks_at_caravan(self)) {
		if (!lf_steeds_enter_caravan(self, &error))
			lf_session_post_message(self->session, error->message);
		return TRUE;
	}
	if (!lf_steeds_find_yard(self, &kind))
		return FALSE;
	g_signal_emit_by_name(self, "yard-activated", kind);
	return TRUE;
}

/* ================================================================== */
/* The trade                                                          */
/* ================================================================== */

static LfSteedOffer *
offer_new(
	LfSteedOfferAction  action,
	gchar              *label,
	gint                price,
	guint               steed,
	gboolean            available
){
	LfSteedOffer *offer;

	offer = g_new0(LfSteedOffer, 1);
	offer->ref_count = 1;
	offer->action = action;
	offer->label = label;
	offer->price = price;
	offer->steed = steed;
	offer->available = available;
	return offer;
}

/* three coats for this town this week */
static void
stable_coats(
	LfSteeds    *self,
	LfHorseCoat *out
){
	g_autofree gchar *place = NULL;
	LfWorldTime *clock;
	guint seed;
	guint week;
	guint i;
	guint taken;

	place = lf_steeds_place_name(self);
	clock = lf_session_get_world_time(self->session);
	week = clock != NULL ? (guint)lf_world_time_get_day_of_year(clock) / 7u : 0u;
	seed = g_str_hash(place != NULL ? place : "") ^ (week * 2654435761u);
	taken = 0;
	for (i = 0; i < 3; i++) {
		guint coat;

		coat = (seed >> (i * 5)) % LF_HORSE_COAT_COUNT;
		/* distinct coats: walk on past the ones taken */
		while ((taken & (1u << coat)) != 0)
			coat = (coat + 1) % LF_HORSE_COAT_COUNT;
		taken |= 1u << coat;
		out[i] = (LfHorseCoat)coat;
	}
}

static gboolean
in_yard_reach(
	LfSteeds *self,
	LfSteed  *steed
){
	return steed->state != LF_STEED_STATE_STABLED &&
	       lf_steeds_is_near(self, steed->id, YARD_STEED_REACH);
}

GPtrArray *
lf_steeds_get_offers(
	LfSteeds        *self,
	LfSteedYardKind  kind
){
	g_autofree gchar *place = NULL;
	GPtrArray *offers;
	LfHorseCoat coats[3];
	gboolean room;
	gint gold;
	guint i;

	g_return_val_if_fail(LF_IS_STEEDS(self), NULL);

	offers = g_ptr_array_new_with_free_func((GDestroyNotify)lf_steed_offer_unref);
	if (!lf_steeds_is_enabled(self) || self->session == NULL)
		return offers;
	gold = lf_economy_gold_amount(self->session);
	room = self->steeds->len < LF_STEEDS_MAX;
	place = lf_steeds_place_name(self);

	if (kind == LF_STEED_YARD_STABLE) {
		stable_coats(self, coats);
		for (i = 0; i < 3; i++) {
			LfSteedOffer *offer;
			gint price;

			price = lf_horse_coat_get_price(coats[i]);
			offer = offer_new(LF_STEED_OFFER_BUY_HORSE,
			                  g_strdup_printf("Buy a %s horse (%d)", lf_horse_coat_get_name(coats[i]), price),
			                  price, 0, room && gold >= price);
			offer->coat = coats[i];
			g_ptr_array_add(offers, offer);
		}
	} else {
		for (i = LF_WAGON_SIZE_SMALL; i <= LF_WAGON_SIZE_LARGE; i++) {
			LfSteedOffer *offer;
			gint price;

			price = lf_wagon_size_get_price((LfWagonSize)i);
			offer = offer_new(LF_STEED_OFFER_BUY_WAGON,
			                  g_strdup_printf("Buy a %s, %.0f kg (%d)",
			                                  lf_wagon_size_get_name((LfWagonSize)i),
			                                  lf_wagon_size_get_capacity((LfWagonSize)i), price),
			                  price, 0, room && gold >= price);
			offer->size = (LfWagonSize)i;
			g_ptr_array_add(offers, offer);
		}
	}

	/* --- the player's own steeds --- */
	for (i = 0; i < self->steeds->len; i++) {
		LfSteed *steed;
		gboolean here;

		steed = (LfSteed *)g_ptr_array_index(self->steeds, i);
		here = in_yard_reach(self, steed);
		if (kind == LF_STEED_YARD_STABLE && steed->kind == LF_STEED_KIND_HORSE) {
			if (steed->state == LF_STEED_STATE_STABLED) {
				if (g_strcmp0(steed->place, place) == 0)
					g_ptr_array_add(offers, offer_new(LF_STEED_OFFER_FETCH,
					                g_strdup_printf("Take %s from the stable", steed->name),
					                0, steed->id, room));
				continue;
			}
			if (!here)
				continue;
			g_ptr_array_add(offers, offer_new(LF_STEED_OFFER_FEED,
			                g_strdup_printf("Feed and rest %s (%d)", steed->name, FEED_PRICE),
			                FEED_PRICE, steed->id,
			                gold >= FEED_PRICE && (steed->hunger > 0.0 || steed->stamina < 100.0)));
			if (steed->state != LF_STEED_STATE_RIDDEN) {
				g_ptr_array_add(offers, offer_new(LF_STEED_OFFER_STABLE,
				                g_strdup_printf("Stable %s here (%d)", steed->name, STABLE_PRICE),
				                STABLE_PRICE, steed->id, gold >= STABLE_PRICE));
				g_ptr_array_add(offers, offer_new(LF_STEED_OFFER_SELL,
				                g_strdup_printf("Sell %s (%d)", steed->name,
				                                lf_horse_coat_get_price(steed->coat) / 2),
				                -lf_horse_coat_get_price(steed->coat) / 2, steed->id, TRUE));
			}
		} else if (kind == LF_STEED_YARD_WAGON && steed->kind == LF_STEED_KIND_WAGON && here) {
			LfItemCollection *cargo;
			gint cost;

			cost = lf_wagon_get_repair_cost(steed->size, steed->condition);
			if (cost > 0)
				g_ptr_array_add(offers, offer_new(LF_STEED_OFFER_REPAIR,
				                g_strdup_printf("Mend %s, %.0f%% (%d)", steed->name, steed->condition, cost),
				                cost, steed->id, gold >= cost));
			cargo = lf_steeds_get_cargo(self, steed->id);
			if (steed->state != LF_STEED_STATE_RIDDEN)
				g_ptr_array_add(offers, offer_new(LF_STEED_OFFER_SELL,
				                g_strdup_printf("Sell %s (%d)", steed->name,
				                                lf_wagon_size_get_price(steed->size) / 2),
				                -lf_wagon_size_get_price(steed->size) / 2, steed->id,
				                cargo == NULL || lf_item_collection_get_count(cargo) == 0));
		}
	}
	return offers;
}

/* charges @price, or refuses with nothing changed */
static gboolean
charge(
	LfSteeds  *self,
	gint       price,
	GError   **error
){
	if (price <= 0)
		return TRUE;
	if (lf_economy_gold_amount(self->session) < price) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You do not have enough gold.");
		return FALSE;
	}
	(void)lf_economy_deduct_gold(self->session, price);
	return TRUE;
}

/* the steed an offer acts on, checked to be where the offer needs it */
static LfSteed *
offer_steed(
	LfSteeds      *self,
	LfSteedOffer  *offer,
	GError       **error
){
	LfSteed *steed;

	steed = lf_steeds_find(self, offer->steed);
	if (steed == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That steed is not yours.");
		return NULL;
	}
	if (offer->action == LF_STEED_OFFER_FETCH) {
		if (steed->state != LF_STEED_STATE_STABLED) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is not in a stable.", steed->name);
			return NULL;
		}
		return steed;
	}
	if (!in_yard_reach(self, steed)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is not here.", steed->name);
		return NULL;
	}
	if ((offer->action == LF_STEED_OFFER_STABLE || offer->action == LF_STEED_OFFER_SELL) &&
	    steed->state == LF_STEED_STATE_RIDDEN) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Dismount first.");
		return NULL;
	}
	return steed;
}

gboolean
lf_steeds_take_offer(
	LfSteeds      *self,
	LfSteedOffer  *offer,
	GError       **error
){
	g_autoptr(LfSteed) bought = NULL;
	g_autofree gchar *place = NULL;
	LfSteed *steed;
	gint map_x;
	gint map_y;

	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);
	g_return_val_if_fail(offer != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_steeds_is_enabled(self) || self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "steeds.enabled is off");
		return FALSE;
	}
	switch (offer->action) {
	case LF_STEED_OFFER_BUY_HORSE:
	case LF_STEED_OFFER_BUY_WAGON:
		if (self->steeds->len >= LF_STEEDS_MAX) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You cannot keep more than %d steeds.",
			            LF_STEEDS_MAX);
			return FALSE;
		}
		if (!charge(self, offer->price, error))
			return FALSE;
		bought = offer->action == LF_STEED_OFFER_BUY_HORSE ?
		         lf_steed_new_horse(lf_horse_coat_get_name(offer->coat), offer->coat) :
		         lf_steed_new_wagon(offer->size);
		return lf_steeds_own(self, bought, error) != 0;

	case LF_STEED_OFFER_FEED:
		if ((steed = offer_steed(self, offer, error)) == NULL || !charge(self, offer->price, error))
			return FALSE;
		lf_steed_feed(steed, 100.0, 2.0);
		steed->stamina = 100.0;
		break;

	case LF_STEED_OFFER_STABLE:
		if ((steed = offer_steed(self, offer, error)) == NULL || !charge(self, offer->price, error))
			return FALSE;
		place = lf_steeds_place_name(self);
		steed->state = LF_STEED_STATE_STABLED;
		g_free(steed->place);
		steed->place = g_steal_pointer(&place);
		if (lf_world_get_map_pixel(lf_session_get_world(self->session), &map_x, &map_y)) {
			steed->map_x = map_x;
			steed->map_y = map_y;
		}
		steed->hunger = 0.0;
		/* the active horse stays here: the next one, or none, rides */
		if (steed->id == self->active_horse) {
			guint i;

			self->active_horse = 0;
			for (i = 0; i < self->steeds->len && self->active_horse == 0; i++) {
				LfSteed *other;

				other = (LfSteed *)g_ptr_array_index(self->steeds, i);
				if (other->kind == LF_STEED_KIND_HORSE && other->state != LF_STEED_STATE_STABLED)
					self->active_horse = other->id;
			}
			/* no horse to ride: its item waits at the stable too */
			lf_steeds_set_item(self, LF_STEED_KIND_HORSE, self->active_horse != 0);
		}
		break;

	case LF_STEED_OFFER_FETCH:
		if ((steed = offer_steed(self, offer, error)) == NULL)
			return FALSE;
		place = lf_steeds_place_name(self);
		if (g_strcmp0(place, steed->place) != 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is stabled in %s.", steed->name,
			            steed->place != NULL ? steed->place : "another town");
			return FALSE;
		}
		steed->state = LF_STEED_STATE_FOLLOWING;
		g_clear_pointer(&steed->place, g_free);
		steed->has_position = FALSE;
		(void)lf_steeds_place_beside(self, steed->id, NULL);
		if (self->active_horse == 0 && lf_steeds_set_active(self, steed->id, error) == FALSE)
			return FALSE;
		break;

	case LF_STEED_OFFER_REPAIR:
		if ((steed = offer_steed(self, offer, error)) == NULL)
			return FALSE;
		if (!charge(self, lf_wagon_get_repair_cost(steed->size, steed->condition), error))
			return FALSE;
		steed->condition = 100.0;
		steed->distance = 0.0;
		break;

	case LF_STEED_OFFER_SELL:
		if ((steed = offer_steed(self, offer, error)) == NULL)
			return FALSE;
		{
			gint price;

			price = steed->kind == LF_STEED_KIND_HORSE ? lf_horse_coat_get_price(steed->coat) / 2 :
			        lf_wagon_size_get_price(steed->size) / 2;
			if (!lf_steeds_remove(self, steed->id, error))
				return FALSE;
			(void)lf_economy_pay_player(self->session, price);
		}
		return TRUE;

	default:
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "unknown offer");
		return FALSE;
	}
	lf_steeds_simulate(self, 0.0, 0.0);
	lf_steeds_emit_changed(self);
	return TRUE;
}
