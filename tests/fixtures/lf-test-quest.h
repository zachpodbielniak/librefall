/*
 * lf-test-quest.h - a scripted quest world and invented quest data
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LfTqmWorld implements every LfQuestWorld member with state the tests
 * set directly (time, level, gold, where the player is ...) and logs
 * every request the machine makes as a short string, so tests assert
 * on the log.  Log formats:
 *
 *   message:<kind nick>:<id>:<first line>
 *   prompt:<prompt id>:<message id>:<buttons>
 *   give:<item>:<target>:<mode nick>     take:<item>
 *   place:<resource>:<site name>:<marker>
 *   spawn:<foe>:<count>:<send>           foe:<command nick>:<foe>:<value>
 *   flags:<resource>:<flags>             ended:<quest name>
 *   talk:<kind nick>:<place>:<person>:<item>:<message>
 *   face:add|drop:<resource>             reveal:<site name>:<read map>
 *   teleport:<site name>:<marker>        media:<kind nick>:<id>:<name>
 *   effect:<effect nick>:<value>:<text>  reputation:<faction>:<delta>
 *   legal:<delta>
 *
 * Resources print as their quest symbol names.  Every place is bound
 * to a building at map pixel (100 + resource index, 200) named
 * "Site-<symbol>"; persons are "Npc-<symbol>", items "Thing-<symbol>",
 * foes "Beast-<symbol>".
 *
 * The Daggerfall Unity data below is invented: tables with made-up
 * names and numbers in the Quests-*.txt format, and quest scripts in
 * the quest text format.  No Bethesda text.
 */

#ifndef LF_TEST_QUEST_H
#define LF_TEST_QUEST_H

#include <librefall.h>

G_BEGIN_DECLS

#define LF_TYPE_TQM_WORLD (lf_tqm_world_get_type())

G_DECLARE_FINAL_TYPE(LfTqmWorld, lf_tqm_world, LF, TQM_WORLD, GObject)

struct _LfTqmWorld {
	GObject          parent_instance;

	guint64          time;              /* game seconds */
	gint             level;
	gint             skills[LF_SKILL_COUNT];
	gint             attributes[8];
	gint             gold;
	GHashTable      *reputation;        /* faction -> value */
	gint             environment[4];    /* LfQuestEnvironment -> index */
	gboolean         in_town;
	gboolean         bind_places;       /* default TRUE */
	gboolean         spawn_ok;          /* default TRUE */
	gboolean         fail_bind;         /* bind_resource fails with an error */

	/* where the player is */
	LfQuestSiteKind  here_kind;
	gint             here_x;
	gint             here_y;
	gint             at_type_p1;        /* -1: no building or dungeon */
	gint             at_type_p2;

	GHashTable      *held;              /* "uid:item" items the player carries */
	GHashTable      *names;             /* symbol -> the name it binds to, else "<Prefix>-<symbol>" */
	GPtrArray       *log;               /* strings, see the header */
	guint            last_prompt;
};

/* a world at noon of day 10 (time 10 * 86400 + 12 * 3600), level 5 */
LfTqmWorld *
lf_tqm_world_new(void);

/* moves the player to the building a place resource was bound to */
void
lf_tqm_world_go_to_place(
	LfTqmWorld *self,
	guint       place
);

/* moves the player nowhere in particular */
void
lf_tqm_world_go_nowhere(LfTqmWorld *self);

/* gives or takes a quest item directly (as the inventory would) */
void
lf_tqm_world_set_held(
	LfTqmWorld *self,
	guint64     uid,
	guint       item,
	gboolean    held
);

/* binds every resource of the symbol @symbol to @name (two letters of
 * one name, as Daggerfall's item names are) */
void
lf_tqm_world_name(
	LfTqmWorld  *self,
	const gchar *symbol,
	const gchar *name
);

/* number of log entries starting with @prefix */
guint
lf_tqm_world_count(
	LfTqmWorld  *self,
	const gchar *prefix
);

/* asserts an entry starting with @prefix exists; prints the log otherwise */
void
lf_tqm_world_assert_logged(
	LfTqmWorld  *self,
	const gchar *prefix
);

/* empties the log */
void
lf_tqm_world_clear_log(LfTqmWorld *self);

/* the invented Daggerfall Unity tables, loaded */
LfQuestDfuTables *
lf_tqm_tables(void);

/* writes the invented tables as Quests-*.txt files into @dir */
void
lf_tqm_write_tables(const gchar *dir);

/* an invented quest exercising every resource and task form */
extern const gchar *lf_tqm_quest_main;

/* an invented quest with one line per action template (every DFU class) */
extern const gchar *lf_tqm_quest_all_actions;

/* an invented quest the main one starts ("start quest TQSUB") */
extern const gchar *lf_tqm_quest_sub;

/* parses invented quest text with the invented tables; asserts success */
LfQuest *
lf_tqm_parse(const gchar *text);

/* a machine loader returning lf_tqm_parse() of the quests above by name */
LfQuest *
lf_tqm_loader(
	LfQuestMachine  *machine,
	const gchar     *name,
	gpointer         user_data,
	GError         **error
);

G_END_DECLS

#endif /* LF_TEST_QUEST_H */
