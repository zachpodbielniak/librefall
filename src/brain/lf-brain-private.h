/*
 * lf-brain-private.h - the brain's facts, goals, actions and decisions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M24.  The brain (lf-brain.h, docs/brain/) plays in a loop:
 *
 *   sense     LfBrainFacts from what the player sees (the control
 *             layer's status and quests observers, the quest log's
 *             objectives and waypoints, the prompt on the screen)
 *   ask       the decision model's judgments only a reader of the
 *             game's text can make (lf-brain-ask.c): kept in
 *             LfBrainJudgments
 *   decide    lf_brain_decide(): a pure table of priorities over the
 *             facts, the judgments, the goal and the brain's memory of
 *             what it tried (lf-brain-decide.c)
 *   act       the decision through the player's own paths
 *             (lf-brain-act.c): control commands (the agent's walks,
 *             the travel map, the conversation, fights, loot) and the
 *             game's services (a guild's, a quest item's use)
 *
 * lf_brain_decide() is pure: the tests give it facts and get the action
 * back (tests/test-brain.c).
 */

#ifndef LF_BRAIN_PRIVATE_H
#define LF_BRAIN_PRIVATE_H

#include <glib.h>
#include <json-glib/json-glib.h>

#include "librefall.h"

G_BEGIN_DECLS

/* the quests of the log the brain keeps, at most */
#define LF_BRAIN_MAX_QUESTS (12)
/* the hostile units the facts list, at most */
#define LF_BRAIN_MAX_FOES (8)
/* the decisions the status keeps */
#define LF_BRAIN_MAX_DECISIONS (64)
/* the metres within which a hostile is fought */
#define LF_BRAIN_FIGHT_RADIUS (16.0)
/* the radius a fight goes on within: past the trip's own check
 * (LF_TRAVEL_ENEMY_RANGE), so a fight ended leaves the way clear */
#define LF_BRAIN_FIGHT_REACH (LF_TRAVEL_ENEMY_RANGE + 2.0)
/* trips refused for foes about in a row before every hostile within the
 * trip's range is fought, those left alone included */
#define LF_BRAIN_TRIP_BLOCKED (2)
/* trips refused for foes about in a row, the fights past, before Recall
 * takes the player back to its anchor elsewhere */
#define LF_BRAIN_TRIPS_BLOCKED_RECALL (6)

/* M24: the walk to a quest's global setter (LF_BRAIN_ACTION_USE), seconds:
 * Lysandus' Tomb's way is about five minutes of play */
#define LF_BRAIN_USE_TIMEOUT (1500.0)
/* the purse kept when the rest goes to the bank for a weapon's weight
 * (400 pieces a kilogram: 13 785 gold weighed 34 kg, and the mithril
 * weapon a Lich needed did not fit) */
#define LF_BRAIN_PURSE_KEEP (5000)
/* the metres within which bodies and treasure are looted */
#define LF_BRAIN_LOOT_RADIUS (10.0)
/* a "yes" of the model (lrg-decision.h LRG_JUDGMENT_YES) */
#define LF_BRAIN_YES (0.7)
/* the times an objective is tried while the quest stays as it is */
#define LF_BRAIN_OBJECTIVE_TRIES (3)
/* the stalls on one run (its objective tried out, time let pass) before
 * the waits are a whole day each */
#define LF_BRAIN_STALLS_FOR_DAYS (3)

/* stalls on one objective before the next pick leaves it out while
 * another of its quest is open (lf-brain-ask.c ask_objective()) */
#define LF_BRAIN_STALLS_SWITCH (2)

/* the load past which the brain loots no more (encumbrance ratio): a run
 * carried 1558 items, 34 times the most it could, and no weapon it bought
 * fitted in the pack */
#define LF_BRAIN_LOOT_LOAD (0.9)
/* the stalls (or a trap the save at the door got the player out of)
 * after which the objective is given up: no more tries, the waits
 * outside until the quest's clock ends the run */
#define LF_BRAIN_STALLS_ABANDON (6)
/* ... for the level work of the story's goals: any guild run levels the
 * player, and a run's dungeon walks that cannot reach its foe cost
 * half an hour each (a Wereboar in Evelyrrya Cultus held a run three
 * hours on one game day) */
#define LF_BRAIN_STALLS_ABANDON_WORK (3)
/* the fist fights tried on one foe before it is left alone */
#define LF_BRAIN_BARE_TRIES (4)
/* the same failure in a row before the goal fails on it */
#define LF_BRAIN_MAX_SAME_FAILURES (40)
/* the same "stuck" failure outside this many times in a row: a trip
 * into the town the player is in (again at each multiple) */
#define LF_BRAIN_UNSTICK_AFTER (8)
/* failed actions of any kind in a row (two failures taking turns never
 * count as the same one) before time is let pass: two hours each time */
#define LF_BRAIN_FAIL_STREAK_WAIT (12)
/* failed actions in a row (the waits between them did not help: a foe
 * wedged against the player) before the last stage's save is loaded */
#define LF_BRAIN_FAIL_STREAK_RELOAD (4 * LF_BRAIN_FAIL_STREAK_WAIT)
/* "no path" inside this many times in a row: the save at the door is loaded */
#define LF_BRAIN_TRAPPED (10)

/* walks in a town's streets that failed stuck in a row before a trip to
 * the town itself sets the player down at its gate */
#define LF_BRAIN_STREET_STUCK (4)
/* the waits (four to six hours each, about six weeks) with nothing to do before the goal fails */
#define LF_BRAIN_MAX_IDLE_WAITS (400)
/* walks to a tavern's door that failed in a row before a wait goes on
 * where the player stands (undead in the way, no tavern streamed in) */
#define LF_BRAIN_DOOR_FAILS (3)
/* the game seconds between two lessons at a guild (lf_economy_train()'s
 * cooldown, twelve hours) */
#define LF_BRAIN_TRAIN_COOLDOWN (12 * 3600)
/* the gold of one gift to a temple that would not take the player: a
 * gift raises the standing by one with a chance of (2 x gold / |standing|
 * + 1) in 101, so the smallest gifts buy the most standing per gold */
#define LF_BRAIN_DONATION (1)
/* stands for pursuing guards that do not come (stuck behind a wall)
 * before the play goes on (the record stays for the next one met) */
#define LF_BRAIN_PURSUIT_STANDS (6)
/* the worth of loot carried that makes a trip to a store worth it */
#define LF_BRAIN_LOOT_TO_SELL (40)
/* the loan taken when the purse cannot pay a lesson or a passage and no
 * loot is left to sell (a level 1 character may borrow 50 000) */
#define LF_BRAIN_LOAN (3000)
/* a purse below this after a court's fine takes the region's loan by
 * day, before a trip it cannot pay sends the brain on foot past a clock */
#define LF_BRAIN_GOLD_RESERVE (200)
/* the temples' price of a disease's cure (guilds.yaml cure/per-disease) */
#define LF_BRAIN_CURE_PRICE (250)
/* the days the brain sets out for a cure before it pauses two days */
#define LF_BRAIN_CURE_TRIES (3)
/* the purse a weapon of a better material is shopped for with (and kept after) */
#define LF_BRAIN_WEAPON_GOLD (400)
/* a region's legal reputation below this sends the watch after the
 * player in its towns as a criminal conspiracy (DFU PlayerEntity:
 * below -10, 5% a minute where a person sees the player) */
#define LF_BRAIN_LEGAL_WATCHED (-10)
/* a spell cast at a foe is cast from this near (a touch spell's reach),
 * walked to within LF_BRAIN_CAST_APPROACH seconds */
#define LF_BRAIN_CAST_REACH (1.5)
#define LF_BRAIN_CAST_APPROACH (30.0)
/* game seconds waited after a cast at a foe for its animation to end */
#define LF_BRAIN_CAST_SETTLE (1.5)

/* the purse a stalled chapter's foe sends the brain to fill (loot sold,
 * a loan) before the shop for a weapon of its metal: an elven blade
 * costs more than the half of 400 a purchase may spend */
#define LF_BRAIN_STORY_WEAPON_GOLD (2500)
/* the game seconds without the goal moving on before it fails (90 days: a
 * guild run given up waits for its clock, a round trip times 2.5) */
#define LF_BRAIN_MAX_IDLE_SECONDS (90 * 86400)

/*
 * LfBrainGoalKind:
 * What the brain plays for (docs/brain/goals.org).
 */
typedef enum {
	LF_BRAIN_GOAL_PLAY,      /* free play: the quests of the log, then work from guilds */
	LF_BRAIN_GOAL_OPENING,   /* the character, the Hold, Daggerfall, Brisienna */
	LF_BRAIN_GOAL_GUILD,     /* join a guild (service or initiation) and play its first quest */
	LF_BRAIN_GOAL_DAEDRA,    /* summon a Daedra Prince and play its quest to the artifact */
	LF_BRAIN_GOAL_MAINQUEST, /* the main quest to the game's completion */
	LF_BRAIN_GOAL_ENDING     /* the main quest, the Mantella given to one side */
} LfBrainGoalKind;

/*
 * LfBrainGoal:
 * A parsed goal: "guild:The Fighters Guild@Daggerfall" gives kind GUILD,
 * name "The Fighters Guild", town "Daggerfall".
 */
typedef struct {
	LfBrainGoalKind kind;
	gchar          *text;     /* as given */
	gchar          *name;     /* the guild, the Prince, the ending; NULL */
	gchar          *town;     /* where; NULL: the goal's own default */
	gchar          *region;   /* the town's region; NULL: the town's name */
} LfBrainGoal;

/* the objectives of one quest the facts keep, at most */
#define LF_BRAIN_MAX_OBJECTIVES (6)

/*
 * LfBrainObjective:
 * One objective of a quest run, as the quest log lists it.
 */
typedef struct {
	LfQuestObjectiveKind kind;
	gchar                text[160];
	gchar                target[64];
	gboolean             sited;      /* the log knows where */
	gint                 total;      /* what its progress counts to (a level to reach), -1 */
	gboolean             undone;     /* a delivery whose item is not carried: nothing to do for it yet */
	gboolean             taken;      /* a delivery whose run gave its item to another already: never made */
} LfBrainObjective;

/*
 * LfBrainQuest:
 * One run of the quest log, with its first objective and the guidance's
 * waypoint to it.
 */
typedef struct {
	guint64               uid;
	gchar                *quest;       /* "C0B00Y00" */
	gchar                *title;
	gchar                *journal;     /* the newest step, "" without */
	gboolean              has_objective;
	LfQuestObjectiveKind  kind;
	gchar                *objective;   /* "Speak with Lady Brisienna at The Dirty Pit" */
	gchar                *target;      /* the resource's name, "" unknown */
	gchar                *task;        /* the objective's task symbol */
	gint                  n_objectives;
	LfQuestWaypointStep   step;        /* NONE without a site */
	gchar                *label;       /* the waypoint's "Exit", "Daggerfall" ... */
	gfloat                distance;    /* to the waypoint, -1 without */
	gint                  map_x;
	gint                  map_y;
	gboolean              carried;     /* a delivery's item is carried */
	gboolean              holds_item;  /* the item of any of its deliveries is carried */
	gboolean              site_locked; /* a person's building in this town is locked at this hour (a hall by night) */
	guint                 n_objs;      /* every objective, the waypoint's chosen among them */
	LfBrainObjective      objs[LF_BRAIN_MAX_OBJECTIVES];
} LfBrainQuest;

/*
 * LfBrainFoe:
 * A hostile living unit near the player.
 */
typedef struct {
	gint64   id;
	gchar    name[64];
	gfloat   distance;
	gint     level;
	gboolean immune;          /* a fight could not hurt its kind: blades do not touch it */
} LfBrainFoe;

/* the spells the facts list, at most */
#define LF_BRAIN_MAX_SPELLS (16)

/*
 * LfBrainSpell:
 * One spell of the spellbook.
 */
typedef struct {
	gchar    name[48];
	gint     cost;            /* magicka */
	gboolean harms;           /* it damages the health of a target not the caster (Damage-Health) */
} LfBrainSpell;

/*
 * LfBrainFacts:
 * What the brain sensed in one go.  Strings are owned
 * (lf_brain_facts_clear()).
 */
typedef struct {
	gdouble  clock;           /* session seconds */
	gboolean have_world;      /* the session runs a world */
	gboolean chargen;         /* no character yet: the creation waits */
	LfSpace  space;
	gchar   *location;        /* "" unknown */
	gchar   *region;
	gboolean in_town;         /* the exterior of a town (a city, a village) */
	gboolean in_tavern;       /* inside a tavern (a room to wait the night in) */
	gint     hour;
	gint     day;             /* game days since the start */
	gint64   game_seconds;    /* the game clock */
	gboolean night;           /* the streets are empty and haunted (17:00 .. 6:00, DFU IsNight) */
	gint     map_x;
	gint     map_y;

	/* the character */
	gchar   *name;
	gchar   *class_name;
	gint     level;
	gint     gold;
	gboolean dead;
	gboolean paralyzed;       /* a spell holds the player still */
	gboolean silenced;        /* no spell can be cast (a silence, a beast's form under the full moon) */
	gdouble  health;          /* 0 .. 1 */
	gdouble  fatigue;
	gdouble  magicka;
	gboolean god_mode;

	/* around */
	guint      n_foes;
	LfBrainFoe foes[LF_BRAIN_MAX_FOES];
	guint      n_loot;         /* bodies and treasure piles with items */
	gfloat     nearest_loot;   /* metres, -1 without */
	gint       n_people;       /* persons of the active space */
	guint      n_spells;
	LfBrainSpell spells[LF_BRAIN_MAX_SPELLS];
	gint       magicka_points; /* the magicka the player has */

	/* the screen */
	gboolean talk_open;
	gboolean prompt;          /* a quest asks yes or no */
	guint64  prompt_uid;
	guint    prompt_id;
	gchar   *prompt_quest;
	gchar   *prompt_text;
	gchar   *message;         /* the newest quest message shown, "" */
	gchar    question[640];   /* a question waiting for a typed answer (a guard's terms, a riddle), "" */
	gint64   unlocker;        /* an action object near whose chain opens a locked door, 0 none */
	gint64   global_setter;   /* M24: in a dungeon, the action object setting a global a running quest waits on, 0 none */
	gboolean surrender;       /* a guard asks "do you surrender?" */
	gboolean court;           /* the player stands in court */
	gboolean pursued;         /* the town's guards pursue the player for a crime */

	/* the quest log */
	guint        n_quests;
	LfBrainQuest quests[LF_BRAIN_MAX_QUESTS];
	guint64      focus;        /* the run the waypoint follows, 0 none */
	guint        n_unread;     /* quest items carried and not read yet */
	gint64       unread[4];    /* their uids */

	/* the goal's faction */
	gint     faction;         /* 0: the goal names none */
	gboolean member;
	gint     rank;
	gint     reputation;
	gboolean can_join;
	gboolean beast_form;      /* a lycanthrope in beast form (nobody answers it) */
	gboolean sun_burns;       /* a vampire by day: a trip is refused (lf_curses_check_fast_travel()) */
	gboolean vampire;         /* the player is a vampire (its trips go by night) */
	gboolean full_moon;       /* a moon is full: a lycanthrope's beast takes over every round */
	gdouble  encumbrance;     /* the weight carried over the most the player carries (1: full) */
	gboolean in_hall;         /* inside the goal's guild hall */
	gboolean has_hall;        /* the town the player is in has the guild's hall */
	gboolean hall_open;       /* the hall is open at this hour */
	gboolean has_tavern;      /* the town the player is in has a tavern */
	gint     crime_tally;     /* toward the guild's letter (initiation) */
	gint64   pack_weapon;     /* the best melee weapon carried while both hands are empty, 0 none */
	gboolean temple;          /* the goal's guild is a temple (it takes donations) */
	gint     train_price;     /* the gold a lesson at the goal's guild costs, 0 none */
	gint     loot_value;      /* the worth of the unworn weapons and armour carried (sellable) */
	gboolean in_store;        /* inside a general store or a pawn shop */
	gboolean in_bank;         /* inside a bank */
	gboolean in_mages_hall;   /* inside a hall of the Mages Guild (it sells spells to anyone) */
	gboolean in_temple;       /* inside a temple (it cures diseases) */
	gboolean in_shop;         /* inside a shop (it sells weapons: a smith, a store, a pawn shop) */
	gboolean has_weapon_shop; /* the town the player is in has a weapon smith or a store */
	gint     weapon_material; /* the material of the weapon the swings use, -1 none */
	gint     need_metal;      /* the material a hostile foe near, or a quest's foe, needs that the weapon is not, 0 none */
	gint     quest_foe_metal; /* the best material a foe an open quest asks for needs (Hircine's wereboar: silver), 0 none */
	gchar    shop_town[64];   /* with quest_foe_metal over the weapon's: the nearest town not yet found weaponless, "" none */
	gchar    shop_town_region[48];
	gboolean has_temple;      /* the town the player is in has one */
	gint     diseases;        /* the diseases the player carries (a lycanthrope's infection is one) */
	gint     poisons;         /* the poisons working on the player (a trap's, a foe's blade) */
	gboolean has_mages_hall;  /* the town the player is in has one */
	gboolean has_levitate;    /* the spellbook holds a spell that levitates */
	gint     levitate_price;  /* the Mages Guild's price of the standard Levitate, 0 unknown */
	gboolean has_recall;      /* the spellbook holds a spell of Teleport alone (Recall) */
	gchar    recall_spell[64]; /* its name in the book, "" */
	gint     recall_price;    /* the Mages Guild's price of the standard Recall, 0 unknown */
	gint     recall_cost;     /* the spell points the book's Recall costs, else the standard one's */
	gboolean has_cure_poison; /* the spellbook holds a spell of Cure-Poison alone */
	gchar    cure_poison_spell[64]; /* its name in the book, "" */
	gint     cure_poison_price; /* the Mages Guild's price of the standard one (looked up while poisoned), 0 */
	gint     cure_poison_cost; /* the spell points the book's costs, else the standard one's */
	gint     max_magicka_points; /* the most magicka the player holds */
	gboolean anchored;        /* a Teleport anchor is set */
	gboolean teleport_choice; /* a Teleport cast waits for its choice: anchor or teleport */
	gboolean exit_walkable;   /* in a dungeon, the exit door is walked to from here (sensed for Recall only: exit_checked) */
	gboolean exit_checked;    /* exit_walkable was sensed (an anchor to set, or an exit walk failed with no path) */
	gint     loan;            /* the gold owed to the region's bank, 0 none; -1 no loan to be had (a default) */
	gint     train_skill;     /* a primary or major skill the guild trains and the purse pays for, -1 none */
	gboolean crime_letter;    /* the guild means to write */
	gboolean invite_sent;     /* the guild's letter came already (its initiation started once) */
	gint     legal_rep;       /* the legal reputation of the player's region (below LF_BRAIN_LEGAL_WATCHED the watch arrests) */
	gchar    clean_town[64];  /* with crime_letter and legal_rep below -10: the nearest town of a region whose standing is not, "" */
	gchar    clean_town_region[48];
	gchar    crime_town[64];  /* an initiation's crimes not done yet: the nearest town or village (no city, no walls), "" */
	gchar    crime_town_region[48];

	/* a Daedra goal: the summoner's coven and a witch of it near */
	gint     summoner;        /* the summoner's faction (the Glenmoril Witches for Hircine), 0 */
	gchar    coven[64];       /* the nearest coven of the summoner's region, "" none */
	gchar    coven_region[48];
	gint64   witch;           /* a person of the summoner's faction in this space, 0 none */

	/* the goal's quests */
	guint64  goal_uid;        /* the run the goal plays, 0 none yet */
	gint     goal_status;     /* 0 none, 1 active, 2 succeeded, 3 failed */
	gboolean game_completed;  /* an ending played */
	gchar   *ending;          /* the ending played, "" */

	/* the agent and the brain's own command */
	gboolean busy;            /* a command or the agent's goal runs */
} LfBrainFacts;

void
lf_brain_facts_clear(LfBrainFacts *facts);

/*
 * LfBrainJudgments:
 * The model's latest answers the table reads (-1: not asked or no
 * answer yet).
 */
typedef struct {
	gdouble prompt_yes;       /* the goal wants "yes" to the prompt on the screen */
	guint   prompt_id;        /* the prompt the answer is about */
	gdouble flee;             /* the fight is to be fled */
	gint    objective;        /* the index (quests[]) of the objective to play next, -1 */
	gdouble accept_offer;     /* the offered work serves the goal */
	gchar  *offer;            /* the offer the answer is about */
	gchar  *crime;            /* "pickpocketing", "murder", "" none: what gets the guild's letter */
	gchar  *chargen_class;    /* the class picked for the goal, NULL */
	GHashTable *picks;        /* quest uid (string) -> the objective's text the model put first */
	gchar  *answer_for;       /* the question the answer is about */
	gchar  *answer;           /* the typed answer the model picked */
	GPtrArray *wrong;         /* answers to answer_for the game refused: not offered again */
	gchar  *spell_foe;        /* the foe the spell answer is about */
	gchar  *spell;            /* the spell that harms it, "" none */
} LfBrainJudgments;

void
lf_brain_judgments_clear(LfBrainJudgments *judgments);

/*
 * LfBrainActionKind:
 * What the brain does next; one runs at a time.
 */
typedef enum {
	LF_BRAIN_ACTION_NONE,      /* nothing this time (wait for an answer, a command) */
	LF_BRAIN_ACTION_CHARGEN,   /* create the character (the goal's class) */
	LF_BRAIN_ACTION_RELOAD,    /* dead: load the last save */
	LF_BRAIN_ACTION_ANSWER,    /* answer the prompt: number 0 yes, 1 no */
	LF_BRAIN_ACTION_FIGHT,     /* fight the foes near */
	LF_BRAIN_ACTION_CAST,      /* cast the spell (target) at the foe (number its id) */
	LF_BRAIN_ACTION_BARE,      /* weapons do not hurt it: the weapon away, fists (number the foe's id) */
	LF_BRAIN_ACTION_EQUIP,     /* the weapon put away back in hand (number its uid) */
	LF_BRAIN_ACTION_FLEE,      /* leave the space (the exit) */
	LF_BRAIN_ACTION_REST,      /* rest until healed */
	LF_BRAIN_ACTION_LOOT,      /* take everything from the bodies and treasure near */
	LF_BRAIN_ACTION_READ,      /* use (read) a quest item: number its uid */
	LF_BRAIN_ACTION_LEAVE,     /* leave the building or dungeon on foot */
	LF_BRAIN_ACTION_TRAVEL,    /* fast travel: target the place, extra its region */
	LF_BRAIN_ACTION_WAIT,      /* pass time: number the hour to wait to */
	LF_BRAIN_ACTION_ENTER,     /* walk to a building's door and go in: target a name pattern */
	LF_BRAIN_ACTION_JOIN,      /* join the goal's guild through its service */
	LF_BRAIN_ACTION_ASK_WORK,  /* ask the guild's people for work and take it */
	LF_BRAIN_ACTION_FOLLOW,    /* the quest's waypoint: number the run */
	LF_BRAIN_ACTION_MEET,      /* the person the objective names: click them; number the run */
	LF_BRAIN_ACTION_TAKE,      /* the item the objective names: loot it; number the run */
	LF_BRAIN_ACTION_DEFEAT,    /* the objective's foe: fight; number the run */
	LF_BRAIN_ACTION_DROP,      /* leave the objective's item here; number the run */
	LF_BRAIN_ACTION_CRIME,     /* commit the guild's crime once: target the crime */
	LF_BRAIN_ACTION_FOCUS,     /* make a run the focus: number the run */
	LF_BRAIN_ACTION_SUMMON,    /* the witch's service: a Daedra summoned (number the witch's id) */
	LF_BRAIN_ACTION_UNLOCK,    /* the action object (number its id) whose chain opens a locked door */
	LF_BRAIN_ACTION_REPLY,     /* the question's typed answer (target) */
	LF_BRAIN_ACTION_SURRENDER, /* the guard's question: number 1 yes, 0 no */
	LF_BRAIN_ACTION_COURT,     /* the plea (number an LfCourtPlea), the sentence served */
	LF_BRAIN_ACTION_TRAIN,     /* the guild's training: number the LfSkill, extra-less */
	LF_BRAIN_ACTION_DONATE,    /* a gift to the temple (number the gold): its standing may rise */
	LF_BRAIN_ACTION_SELL,      /* the unworn weapons and armour carried, sold in the store the player is in */
	LF_BRAIN_ACTION_BORROW,    /* a loan of the region's bank the player is in (number the gold) */
	LF_BRAIN_ACTION_BUY_SPELL, /* a standard spell (target its name) bought in the Mages Guild hall the player is in */
	LF_BRAIN_ACTION_CURE,     /* the temple the player is in cures every disease (its price) */
	LF_BRAIN_ACTION_BUY_WEAPON, /* the best weapon (the kind in hand, the hardest blow) of material number or better in the shop the player is in, bought and held */
	LF_BRAIN_ACTION_HUMAN_FORM, /* a lycanthrope in beast form changes back (nobody talks to the beast) */
	LF_BRAIN_ACTION_RECALL,    /* cast Recall (target the book's spell): number 0 for the anchor, 1 back to it */
	LF_BRAIN_ACTION_CHOOSE,    /* a Teleport cast's choice: number 0 the anchor here, 1 back to it */
	LF_BRAIN_ACTION_DEPOSIT,   /* gold put into the region's bank the player is in (number the gold) */
	LF_BRAIN_ACTION_USE,       /* walk to an action object (number its id) and use it (Lysandus' coffin) */
	LF_BRAIN_ACTION_DONE,      /* the goal is reached */
	LF_BRAIN_ACTION_FAIL       /* the goal cannot be reached */
} LfBrainActionKind;

/*
 * LfBrainAction:
 * A decision.  Strings are owned (lf_brain_action_clear()).
 */
typedef struct {
	LfBrainActionKind  kind;
	gchar             *target;
	gchar             *extra;
	gint64             number;
	gchar             *why;
} LfBrainAction;

void
lf_brain_action_clear(LfBrainAction *action);

const gchar *
lf_brain_action_kind_nick(LfBrainActionKind kind);

/*
 * LfBrainMemory:
 * What the brain remembers of its own play, read by the table (it never
 * changes it; lf-brain.c does after each action).
 */
typedef struct {
	GHashTable *tries;        /* "UID:TASK:KIND" -> attempts (GINT_TO_POINTER) */
	GHashTable *read;         /* item uids read (gint64 keys as strings) */
	GHashTable *asked;        /* person load ids asked for work (strings) */
	GHashTable *avoid;        /* foe ids a fight could not finish (strings) */
	GHashTable *avoid_names;  /* foe names a fight could not hurt -> game second it ends (gint64 *) */
	GHashTable *bare_tries;   /* foe id (string) -> fist fights tried (GUINT_TO_POINTER) */
	GHashTable *blocked_fought; /* foe ids fought (and not beaten) while trips are blocked */
	GHashTable *untouchable;  /* foe names neither blades nor fists hurt -> game second it ends (gint64 *) */
	GHashTable *signatures;   /* quest uid (string) -> its open objectives' texts: a change starts its tries over */
	guint64     stowed;       /* the weapon put away for a fist fight, 0 none */
	guint       idle_waits;   /* waits with nothing to do, in a row */
	gint64      idle_since;   /* the game second the goal last moved on, -1 not yet */
	guint       crimes;       /* crimes committed for the goal */
	guint       loots;        /* loots since the last fight */
	guint       sentenced;    /* court sentences served (their fines empty the purse) */
	gint        work_failed_day; /* the day nobody of the guild had work for the player */
	gint        cure_day;     /* the day the brain last set out for a temple's cure, -1 */
	gint        cure_refused_day; /* the day a temple refused the cure (its price), -1 */
	guint       cure_tries;   /* the days set out for a cure since the last one (0 when well) */
	gint        need_metal;   /* the best material a foe met needed (a wraith's silver), 0 none */
	gint        weapon_day;   /* the day a shop was tried for such a weapon, -1 */
	guint       reloads;
	guint       entry_traps;
	guint       out_of_town;  /* walks out of a town to end a pursuit (their way turns each time) */  /* loads of the save at the door since the player was last outside */
	guint64     last_door;    /* the door of the building last entered (lf_brain_act_get_door()) */
	guint       street_stuck; /* walks in a town's streets that ended stuck or with no path since one arrived (LF_BRAIN_STREET_STUCK) */
	gboolean    fought;       /* the last action was a fight */
	gboolean    hall_tried;   /* entering the hall failed once at this hour */
	gboolean    rest_refused; /* a rest or a trip was refused for foes about: wait indoors first */
	gboolean    seek_unlock;  /* a walk inside failed: a lever or switch near may open the way */
	gint64      trained_at;   /* the game second of the last lesson (or refusal for too recent), -1 never */
	guint       left_in_vain;
	guint       pursuit_stands; /* stands for guards that did not come, in a row */ /* leaves that went through with the player still inside, in a row */
	gint        sold_day;
	guint       store_fails;
	gboolean    need_gold;    /* a trip was refused for its price (a passage): loot to sell */  /* walks to a store's door that failed today */     /* the game day loot was last sold (once a day), -1 never */
	gint        work_reputation; /* the guild's standing when the brain took its work (G_MININT none) */
	gboolean    join_refused; /* the guild would not take the player: the standing too low */
	guint       trips_blocked; /* trips refused "with enemies nearby" in a row */
	guint       door_fails;   /* walks to a door that failed in a row: past LF_BRAIN_DOOR_FAILS, waits where it stands */
	guint64     goal_uid;     /* the run the goal took (ASK_WORK, the letter) */
	gint        recall_intent; /* the choice the Recall cast is for: 0 the anchor, 1 back to it */
	gchar      *anchor_location; /* where the brain set its Recall anchor, NULL none */
	gchar      *questor;      /* who gave the goal's run its work, NULL */
	gchar      *last_failed;  /* the last action that failed, "" */
	guint       same_failures; /* that failure, in a row */
	guint       fail_streak;   /* failed actions of any kind in a row (waits do not break it) */
	guint       streak_waited; /* the streak time was last let pass at */
} LfBrainMemory;

void
lf_brain_memory_init(LfBrainMemory *memory);

void
lf_brain_memory_clear(LfBrainMemory *memory);

guint
lf_brain_memory_tries(
	const LfBrainMemory *memory,
	guint64              uid,
	const gchar         *task,
	LfQuestObjectiveKind kind
);

/* the story's chapters whose site is reached only by levitating (the
 * Mantellan Crux, S0000016; Shedungent's door high on Nulfaga's tower,
 * S0000005): TRUE for one running in @facts */
gboolean
lf_brain_needs_levitate(const LfBrainFacts *facts);

/* whether a chapter that runs may trap the player in a room with no walk back (Medora's chamber): Recall is bought for it */
gboolean
lf_brain_needs_recall(const LfBrainFacts *facts);

/* in a dungeon: whether the exit door is walked to from the feet without a one-way drop (TRUE elsewhere, or when the navigator cannot tell) */
gboolean
lf_brain_exit_reachable(LfBrain *self);

/* --- goals (lf-brain-decide.c) --- */

gboolean
lf_brain_goal_parse(
	const gchar  *text,
	LfBrainGoal  *goal,
	GError      **error
);

void
lf_brain_goal_clear(LfBrainGoal *goal);

/* the goal's town and region (its own default when the goal names none) */
const gchar *
lf_brain_goal_town(const LfBrainGoal *goal);

const gchar *
lf_brain_goal_region(const LfBrainGoal *goal);

/* the goal's guild joins by an initiation quest (the Thieves Guild, the
 * Dark Brotherhood) rather than its service */
gboolean
lf_brain_goal_by_initiation(const LfBrainGoal *goal);

/*
 * lf_brain_decide:
 * @facts: what the brain sensed
 * @judgments: the model's answers
 * @goal: what it plays for
 * @memory: what it tried
 * @action: (out caller-allocates): the decision (cleared first)
 *
 * The table of priorities (docs/brain/brain.org "The table").  Pure.
 *
 * Returns: the stage of the goal the decision serves ("join", "quest")
 */
const gchar *
lf_brain_decide(
	const LfBrainFacts     *facts,
	const LfBrainJudgments *judgments,
	const LfBrainGoal      *goal,
	const LfBrainMemory    *memory,
	LfBrainAction          *action
);

/* --- senses (lf-brain-sense.c) --- */

/*
 * lf_brain_pick_objective:
 * The objective of @quest to play next among those with a site: the
 * model's pick (@pick, when still one of them), else the quest's work
 * before the return to its questor (@questor): foes, items, places,
 * other people, deliveries, then the questor.  Returns its index in
 * quest->objs, -1 when none has a site.  Pure.
 */
gint
lf_brain_pick_objective(
	const LfBrainQuest *quest,
	const gchar        *pick,
	const gchar        *questor
);

void
lf_brain_sense(
	LfBrain      *self,
	LfBrainFacts *facts
);

/* the facts as the JSON state the model reads */
gchar *
lf_brain_facts_to_json(
	const LfBrainFacts *facts,
	const LfBrainGoal  *goal
);

/* --- the questions (lf-brain-ask.c) --- */

/*
 * lf_brain_ask:
 * Asks what the facts call for and reads the answers into @judgments.
 * Returns %TRUE when an answer the table needs is still out (the brain
 * then holds the tick).
 */
gboolean
lf_brain_ask(
	LfBrain                *self,
	LrgDecisionBrain       *questions,
	const LfBrainFacts     *facts,
	const LfBrainGoal      *goal,
	LfBrainJudgments       *judgments
);

/* the probability that the offered work serves the goal (1 without an answer) */
gdouble
lf_brain_ask_offer(
	LfBrain            *self,
	const LfBrainFacts *facts,
	const LfBrainGoal  *goal,
	const gchar        *offer
);

/*
 * lf_brain_ask_sync:
 * Asks @request under @topic and holds the game (the default main
 * context is run) until the answer or brain.answer-timeout.  Returns
 * the answer (a cached one too), %NULL with @error.
 */
LrgJudgments *
lf_brain_ask_sync(
	LfBrain             *self,
	const gchar         *topic,
	LrgDecisionRequest  *request,
	GError             **error
);

/* --- the hands (lf-brain-act.c) --- */

/*
 * lf_brain_act:
 * Starts @action.  Returns %TRUE when it runs on (a pending control
 * call, the agent's goal: lf_brain_act_poll() until it ends), %FALSE
 * when it ended at once (@error set when it failed).
 */
gboolean
lf_brain_act(
	LfBrain              *self,
	const LfBrainAction  *action,
	GError              **error
);

/*
 * lf_brain_act_poll:
 * Returns %TRUE while the started action runs; when it ended, %FALSE
 * with @error set when it failed.
 */
gboolean
lf_brain_act_poll(
	LfBrain  *self,
	GError  **error
);

void
lf_brain_act_cancel(LfBrain *self);

/* the quest run the action running is for, 0 none */
guint64
lf_brain_act_get_uid(LfBrain *self);

/* the foes the fights of the last action killed */
gint64
lf_brain_act_get_kills(LfBrain *self);

/* an activate of the last action was consumed by a quest (or a mod) */
gboolean
lf_brain_act_was_clicked(LfBrain *self);

/* the door the last ENTER walked to, 0 none */
guint64
lf_brain_act_get_door(LfBrain *self);

/* the control command running, NULL between steps */
const gchar *
lf_brain_act_get_running(LfBrain *self);

/* --- what the parts share (lf-brain.c) --- */

LfSession *
lf_brain_get_session(LfBrain *self);

LfControl *
lf_brain_get_control(LfBrain *self);

const LfBrainGoal *
lf_brain_get_goal_parsed(LfBrain *self);

LfBrainMemory *
lf_brain_get_memory(LfBrain *self);

const LfBrainJudgments *
lf_brain_get_judgments(LfBrain *self);

/* the newest prompt seen and not answered (lf-brain.c keeps it from
 * %LF_HOOK_QUEST_PROMPT) */
gboolean
lf_brain_get_prompt(
	LfBrain      *self,
	guint64      *uid,
	guint        *prompt,
	const gchar **quest,
	const gchar **text
);

void
lf_brain_forget_prompt(LfBrain *self);

const gchar *
lf_brain_get_last_message(LfBrain *self);

/* how run @uid ended, from %LF_HOOK_QUEST_ENDED; FALSE while it did not */
gboolean
lf_brain_get_quest_end(
	LfBrain  *self,
	guint64   uid,
	gboolean *success
);

/* the brain met (clicked) a person of run @uid since the start */
gboolean
lf_brain_has_met(
	LfBrain *self,
	guint64  uid
);

/* a guard asked "do you surrender?" / the player stands in court
 * (lf-brain.c keeps them from the crime system's signals) */
gboolean
lf_brain_get_surrender(LfBrain *self);

gboolean
lf_brain_get_court(LfBrain *self);

/*
 * lf_brain_sellable:
 * Whether a store buys @item from the player as loot: a weapon or a
 * piece of armour, not stolen (law.stolen-goods: refused, and the
 * merchant may call the watch), cursed, locked or a quest's.  Worn
 * items and the stowed weapon are the caller's to skip.
 */
gboolean
lf_brain_sellable(
	LfSession *session,
	LfItem    *item
);

/*
 * lf_brain_standard_spell:
 * The standard spell (SPELLS.STD) whose effects hold @effect_key
 * ("Levitate"), as the Mages Guild sells it, with its price there in
 * @price (four times the player's casting cost); NULL when none.
 * Returns: (transfer full) (nullable): the spell
 */
LfEffectBundleSettings *
lf_brain_standard_spell(
	LfSession   *session,
	const gchar *effect_key,
	gint        *price
);

void
lf_brain_forget_crime_asks(LfBrain *self);

/* the ending the game completed with, NULL while it has not */
const gchar *
lf_brain_get_ending(LfBrain *self);

G_END_DECLS

#endif /* LF_BRAIN_PRIVATE_H */
