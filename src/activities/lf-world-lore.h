/*
 * lf-world-lore.h - searchables, ambient text and gravestone epitaphs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.9.  The pure parts of three small things to do in the
 * world, each driven by one of librefall's own tables:
 *
 * - searchables (data/tables/searchables.yaml): which furniture and
 *   container models and which flats (chests, crates, coffins,
 *   sarcophagi, shelves, gravestones, sacks, baskets, pots, remains)
 *   can be searched, and the Luck roll of a search: a seeded function
 *   of the object, the day and the searcher, so a search is the same
 *   however often it is replayed;
 * - ambient text (data/tables/ambient-text.yaml, our own lines): the
 *   line that suits a place, time of day, weather and climate;
 * - epitaphs (data/tables/epitaphs.yaml, our own templates): the words
 *   on a gravestone, a pure function of the world seed and the stone,
 *   with the name from NAMEGEN.DAT when the install has it (our own
 *   name parts otherwise).
 *
 * The session side (cooldowns, saved searches, reading a stone) is
 * #LfActivities (lf-activities.h); see docs/activities/world.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WORLD_LORE_H
#define LF_WORLD_LORE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "formats/lf-namegen-file.h"

G_BEGIN_DECLS

/* =========================================================================
 * Searchables
 * ========================================================================= */

/**
 * LfSearchableKind:
 * @LF_SEARCHABLE_KIND_NONE: not searchable
 * @LF_SEARCHABLE_KIND_CHEST: a chest (model or flat)
 * @LF_SEARCHABLE_KIND_CRATE: a crate or box
 * @LF_SEARCHABLE_KIND_COFFIN: a coffin
 * @LF_SEARCHABLE_KIND_SARCOPHAGUS: a lidded sarcophagus
 * @LF_SEARCHABLE_KIND_SHELF: a shelf of books, jars or skulls
 * @LF_SEARCHABLE_KIND_TOMBSTONE: a gravestone (also read for its epitaph)
 * @LF_SEARCHABLE_KIND_SACK: a grain sack
 * @LF_SEARCHABLE_KIND_BASKET: a basket
 * @LF_SEARCHABLE_KIND_POT: a pot or urn
 * @LF_SEARCHABLE_KIND_REMAINS: bones, skulls and corpse piles: the
 *   rubble of dungeons
 *
 * What a searchable object is.  The nicks ("chest", "remains") are the
 * keys of data/tables/searchables.yaml.
 */
typedef enum {
	LF_SEARCHABLE_KIND_NONE,
	LF_SEARCHABLE_KIND_CHEST,
	LF_SEARCHABLE_KIND_CRATE,
	LF_SEARCHABLE_KIND_COFFIN,
	LF_SEARCHABLE_KIND_SARCOPHAGUS,
	LF_SEARCHABLE_KIND_SHELF,
	LF_SEARCHABLE_KIND_TOMBSTONE,
	LF_SEARCHABLE_KIND_SACK,
	LF_SEARCHABLE_KIND_BASKET,
	LF_SEARCHABLE_KIND_POT,
	LF_SEARCHABLE_KIND_REMAINS
} LfSearchableKind;

GType lf_searchable_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SEARCHABLE_KIND (lf_searchable_kind_get_type())

/**
 * LfSearchFind:
 * @found: %TRUE when the search found something
 * @gold: gold pieces found (0 when an item was found instead)
 * @group: the item's group (%LF_ITEM_GROUP_NONE for gold or nothing)
 * @group_index: the item's index inside @group
 * @chance: the percentage the roll had to beat (for the message)
 *
 * The result of one search (lf_searchable_roll()).
 */
typedef struct {
	gboolean     found;
	gint         gold;
	LfItemGroup  group;
	gint         group_index;
	gint         chance;
} LfSearchFind;

/**
 * lf_searchable_kind_for_model:
 * @model_id: an ARCH3D model id
 *
 * Returns: the kind the searchables table gives the model,
 *   %LF_SEARCHABLE_KIND_NONE for anything else
 */
LfSearchableKind
lf_searchable_kind_for_model(guint model_id);

/**
 * lf_searchable_kind_for_flat:
 * @archive: a TEXTURE archive
 * @record: a record in it
 *
 * Returns: the kind the searchables table gives the flat,
 *   %LF_SEARCHABLE_KIND_NONE for anything else
 */
LfSearchableKind
lf_searchable_kind_for_flat(
	guint archive,
	guint record
);

/**
 * lf_searchable_chance:
 * @kind: a searchable kind
 * @luck: the searcher's live Luck (0 .. 100)
 *
 * The percentage a search succeeds: the kind's base chance plus
 * (Luck - 50) / `luck-divisor`, clamped to `min-chance` .. `max-chance`
 * of the table.
 *
 * Returns: the chance, 0 for %LF_SEARCHABLE_KIND_NONE
 */
gint
lf_searchable_chance(
	LfSearchableKind kind,
	gint             luck
);

/**
 * lf_searchable_roll:
 * @kind: what is searched
 * @seed: the world seed
 * @key: the object's stable key (its place and position hashed)
 * @day: the classic day of the search
 * @luck: the searcher's live Luck
 * @level: the searcher's level (gold grows with it)
 * @out_find: (out caller-allocates): the result
 *
 * One search: the Luck roll against lf_searchable_chance(), then gold
 * (1 .. the kind's `gold` + 2 x @level) or, `item-chance` percent of
 * the time when the kind lists items, one of its items.  A pure function
 * of its arguments.
 *
 * Returns: @out_find->found
 */
gboolean
lf_searchable_roll(
	LfSearchableKind  kind,
	guint64           seed,
	guint64           key,
	guint             day,
	gint              luck,
	gint              level,
	LfSearchFind     *out_find
);

/**
 * lf_searchable_key:
 * @space: the space key (lf_world_get_space_key())
 * @position: (array fixed-size=3): the object's engine position
 *
 * The key of an object in a space: the space and the position rounded
 * to a quarter metre, hashed (64-bit FNV-1a).  Stable across loads.
 *
 * Returns: the key
 */
guint64
lf_searchable_key(
	const gchar  *space,
	const gfloat *position
);

/* =========================================================================
 * Ambient text
 * ========================================================================= */

/**
 * LfAmbientContext:
 * @place: "wilderness", "village", "town", "city", "dungeon",
 *   "graveyard", "tavern" or "interior"
 * @time: "dawn", "day", "dusk" or "night"
 * @weather: (nullable): an #LfWeatherType nick ("rain"), %NULL indoors
 * @climate: (nullable): "desert", "mountain", "rainforest", "swamp",
 *   "subtropical", "woodland", "haunted" or "ocean"; %NULL when unknown
 *
 * Where and when a line is wanted.
 */
typedef struct {
	const gchar *place;
	const gchar *time;
	const gchar *weather;
	const gchar *climate;
} LfAmbientContext;

/**
 * lf_ambient_text_time_of_day:
 * @hour: 0 .. 23
 *
 * Returns: (transfer none): "dawn" (5, 6), "day" (7 .. 17), "dusk" (18,
 *   19) or "night"
 */
const gchar *
lf_ambient_text_time_of_day(gint hour);

/**
 * lf_ambient_text_climate_name:
 * @climate_index: a CLIMATE.PAK value (223 .. 232)
 *
 * Returns: (transfer none) (nullable): its name for
 *   #LfAmbientContext.climate, %NULL for other values
 */
const gchar *
lf_ambient_text_climate_name(gint climate_index);

/**
 * lf_ambient_text_get_count:
 *
 * Returns: the lines of data/tables/ambient-text.yaml (0 when the table
 *   is broken)
 */
guint
lf_ambient_text_get_count(void);

/**
 * lf_ambient_text_get_line:
 * @index: a line, below lf_ambient_text_get_count()
 *
 * Returns: (transfer none) (nullable): the line's text
 */
const gchar *
lf_ambient_text_get_line(guint index);

/**
 * lf_ambient_text_matches:
 * @index: a line
 * @context: where and when
 *
 * Whether every filter the line has (places, times, weathers, climates)
 * holds; a line without a filter matches anything.  A line naming
 * climates never matches an unknown climate, nor one naming weathers a
 * %NULL weather.
 *
 * Returns: %TRUE when the line suits @context
 */
gboolean
lf_ambient_text_matches(
	guint                   index,
	const LfAmbientContext *context
);

/**
 * lf_ambient_text_select:
 * @context: where and when
 * @random: the random source
 * @avoid: a line not to repeat (the last one shown), -1 for none
 *
 * Picks a matching line; lines with more filters (more particular to the
 * moment) weigh more: one plus their filters.  @avoid is only skipped
 * when another line matches.
 *
 * Returns: the line's index, -1 when none matches
 */
gint
lf_ambient_text_select(
	const LfAmbientContext *context,
	LfRandom               *random,
	gint                    avoid
);

/**
 * lf_ambient_text_get_chance:
 *
 * Returns: the table's `chance`: the percentage a check of the ambient
 *   timer shows a line
 */
gint
lf_ambient_text_get_chance(void);

/* =========================================================================
 * Epitaphs
 * ========================================================================= */

/**
 * lf_epitaph_generate:
 * @seed: the world seed
 * @stone: the stone's key (lf_searchable_key() of the stone)
 * @names: (nullable): a name generator (NAMEGEN.DAT), %NULL for our own
 *   name parts
 * @bank: the NAMEGEN bank of the region's people
 *
 * The words on a gravestone: a name, the years (Third Era, the dead
 * aged 6 to 96) and one of the table's templates filled with the name,
 * a trade and kin.  The same @seed, @stone and generator give the same
 * text.
 *
 * Returns: (transfer full): the lines, '\n' separated
 */
gchar *
lf_epitaph_generate(
	guint64          seed,
	guint64          stone,
	LfNameGenerator *names,
	LfNameBank       bank
);

/**
 * lf_epitaph_get_template_count:
 *
 * Returns: the templates of data/tables/epitaphs.yaml
 */
guint
lf_epitaph_get_template_count(void);

G_END_DECLS

#endif /* LF_WORLD_LORE_H */
