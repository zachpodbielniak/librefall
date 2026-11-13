/*
 * lf-brain-ask.c - the questions the brain asks its decision model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M24.  The model is asked only what reading the game's text decides;
 * the table (lf-brain-decide.c) decides everything else.  The topics
 * (one question in flight each, answers cached by libregnum's
 * #LrgDecisionBrain, every question and answer journalled):
 *
 *   class     the character's class for the goal (a Choice of the
 *             eighteen classic classes)
 *   prompt    a quest's yes/no question on the screen: does the goal
 *             want "yes" (a Noul over the prompt's own words)
 *   crime     what makes a guild that finds the player write to them
 *             (a Choice: pickpocketing, murder, none)
 *   flee      the foes near are too much to fight (a Noul; never asked
 *             in god mode)
 *   reply     a question waiting for a typed answer (a guard's terms, a
 *             riddle): a Choice of what the game accepts and yes and no
 *   objective which open objective of a quest comes next (a Choice of the
 *             objectives the log knows a site of, with the journal)
 *   spell     which spell harms a foe blades do not (a Choice of the
 *             spellbook's spells and none)
 *   offer     the work a person offers serves the goal (a Noul;
 *             lf_brain_ask_offer(), from the hands)
 *
 * Every question is asked synchronously (lf_brain_ask_sync()): the game
 * holds until the answer is in, so the same answers make the same run.
 */

#include "brain/lf-brain-private.h"

#include <string.h>

/* the eighteen classic classes, in CLASS*.CFG order */
static const gchar *const classes[] = {
	"Mage", "Spellsword", "Battlemage", "Sorcerer", "Healer", "Nightblade", "Bard", "Burglar", "Rogue",
	"Acrobat", "Thief", "Assassin", "Monk", "Archer", "Ranger", "Barbarian", "Warrior", "Knight", NULL
};

static const gchar *const class_descriptions[] = {
	"a scholar of every school of magic, weak in arms",
	"a fighter who also casts spells",
	"a war wizard: destruction magic and some arms",
	"a caster who absorbs magicka rather than regaining it",
	"a priestly caster of restoration",
	"a stealthy killer with illusion magic",
	"a charming jack of all trades",
	"a burglar: lockpicking and climbing",
	"a cunning blade for hire",
	"an agile climber and jumper",
	"a pickpocket and lockpick of the guilds of thieves",
	"a killer for hire, of the dark brotherhoods",
	"an unarmed fighter of discipline",
	"a fighter with the bow, at home in temples of hunters",
	"a woodsman with the bow and blade",
	"a strong, wild fighter",
	"a soldier, master of every weapon",
	"a noble warrior of the knightly orders, in heavy armour",
	NULL
};

#define CLASS_QUESTION \
	"The player is about to create a character for this goal in The Elder Scrolls II: Daggerfall: %s. " \
	"Which class makes the goal easiest to reach? A guild, temple or knightly order takes members who " \
	"suit it: magic for the Mages Guild, arms for the Fighters Guild and the knightly orders, stealth " \
	"for the Thieves Guild and the Dark Brotherhood."

#define PROMPT_QUESTION \
	"In The Elder Scrolls II: Daggerfall a quest asks the player this yes/no question on the screen:\n\n" \
	"%s\n\nThe player's goal is: %s. Should the player answer yes?"

#define PROMPT_YES \
	"Answering yes takes on the work, accepts the offer, agrees, or moves the story the goal follows on."

#define PROMPT_NO \
	"Answering yes would refuse the goal's side, betray the goal's faction, or take the story away " \
	"from the goal (another ending, another faction's side)."

#define CRIME_QUESTION \
	"In The Elder Scrolls II: Daggerfall the player wants to join %s, a guild that is never joined at a " \
	"hall: it notices a criminal and sends an invitation. Which crime, committed often enough in a town, " \
	"makes this guild send its letter?"

#define FLEE_QUESTION \
	"The player (level %d, %d%% health) is in a fight with the foes listed. Are they too strong to " \
	"fight on, so that the player should run for the exit?"

#define OFFER_QUESTION \
	"In The Elder Scrolls II: Daggerfall a member of %s offers the player this work:\n\n%s\n\n" \
	"The player's goal is: %s. Does taking this work serve the goal?"

/*
 * goal_words:
 * The goal as the questions put it: the story's goals spelled out (the
 * bare "ending:orsinium" made the model refuse Sentinel's queen her
 * chapter, which every ending needs; the chapter then never moved).
 * Returns: (transfer full): the words
 */
static gchar *
goal_words(const LfBrainGoal *goal)
{
	if (goal->kind == LF_BRAIN_GOAL_MAINQUEST)
		return g_strdup("the main quest of Daggerfall played through to its end: every chapter of the story is "
		                "taken on, whoever of the royal courts or the story's people asks");
	if (goal->kind == LF_BRAIN_GOAL_ENDING)
		return g_strdup_printf("the main quest of Daggerfall played through to the %s ending: every chapter of "
		                       "the story is taken on, whoever of the royal courts or the story's people asks "
		                       "(every ending needs all of them); the side is chosen only at the very end, by "
		                       "who is given the Mantella (%s)", goal->name != NULL ? goal->name : "chosen",
		                       goal->text);
	return g_strdup(goal->text);
}

/* a request over the facts' state */
static LrgDecisionRequest *
new_request(
	const LfBrainFacts *facts,
	const LfBrainGoal  *goal
){
	LrgDecisionRequest *request;
	g_autofree gchar *state = NULL;

	request = lrg_decision_request_new();
	state = lf_brain_facts_to_json(facts, goal);
	(void)lrg_decision_request_set_state_json(request, state, NULL);
	return request;
}

/* --- the class --- */

static void
ask_class(
	LfBrain            *self,
	const LfBrainFacts *facts,
	const LfBrainGoal  *goal,
	LfBrainJudgments   *judgments
){
	g_autoptr(LrgDecisionRequest) request = NULL;
	g_autoptr(LrgJudgments) answer = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *question = NULL;
	g_autofree gchar *words = NULL;
	const gchar *pick;

	if (judgments->chargen_class != NULL)
		return;
	request = new_request(facts, goal);
	words = goal_words(goal);
	question = g_strdup_printf(CLASS_QUESTION, words);
	if (!lrg_decision_request_add_choice(request, "class", question, classes, class_descriptions, &error)) {
		g_warning("brain: class: %s", error->message);
		judgments->chargen_class = g_strdup("Spellsword");
		return;
	}
	answer = lf_brain_ask_sync(self, "class", request, &error);
	pick = answer != NULL ? lrg_judgments_get_choice(answer, "class") : NULL;
	if (pick == NULL || !g_strv_contains(classes, pick)) {
		g_message("brain: class: %s; a Spellsword then", error != NULL ? error->message : "no answer");
		pick = "Spellsword";
	}
	judgments->chargen_class = g_strdup(pick);
}

/* --- the prompt --- */

static void
ask_prompt(
	LfBrain            *self,
	const LfBrainFacts *facts,
	const LfBrainGoal  *goal,
	LfBrainJudgments   *judgments
){
	g_autoptr(LrgDecisionRequest) request = NULL;
	g_autoptr(LrgJudgments) answer = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *question = NULL;
	g_autofree gchar *words = NULL;

	if (judgments->prompt_id == facts->prompt_id && judgments->prompt_yes >= 0.0)
		return;
	request = new_request(facts, goal);
	words = goal_words(goal);
	question = g_strdup_printf(PROMPT_QUESTION, facts->prompt_text, words);
	if (!lrg_decision_request_add_noul(request, "yes", question, PROMPT_YES, PROMPT_NO, &error)) {
		g_warning("brain: prompt: %s", error->message);
		return;
	}
	answer = lf_brain_ask_sync(self, "prompt", request, &error);
	judgments->prompt_id = facts->prompt_id;
	judgments->prompt_yes = answer != NULL ? lrg_judgments_get_noul(answer, "yes") : -1.0;
	if (judgments->prompt_yes < 0.0) {
		/* no answer: a quest's question is a yes more often than not */
		g_message("brain: prompt: %s; yes then", error != NULL ? error->message : "no answer");
		judgments->prompt_yes = 1.0;
	}
}

/* --- the crime of an initiation --- */

static void
ask_crime(
	LfBrain            *self,
	const LfBrainFacts *facts,
	const LfBrainGoal  *goal,
	LfBrainJudgments   *judgments
){
	static const gchar *const crimes[] = { "pickpocketing", "murder", "none", NULL };
	static const gchar *const descriptions[] = {
		"picking the pockets of passers-by in the streets",
		"killing townspeople",
		"no crime: the guild is joined some other way",
		NULL
	};
	g_autoptr(LrgDecisionRequest) request = NULL;
	g_autoptr(LrgJudgments) answer = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *question = NULL;
	const gchar *pick;

	if (judgments->crime != NULL)
		return;
	request = new_request(facts, goal);
	question = g_strdup_printf(CRIME_QUESTION, goal->name);
	if (!lrg_decision_request_add_choice(request, "crime", question, crimes, descriptions, &error)) {
		g_warning("brain: crime: %s", error->message);
		return;
	}
	answer = lf_brain_ask_sync(self, "crime", request, &error);
	pick = answer != NULL ? lrg_judgments_get_choice(answer, "crime") : NULL;
	if (pick == NULL) {
		/* no answer (the provider refused: out of credits, r195 asked
		 * on every tick until the run's end): Jev's own answers of
		 * earlier rounds, murder for the Dark Brotherhood and the
		 * pockets of passers-by for any other guild */
		pick = goal->name != NULL && strstr(goal->name, "Brotherhood") != NULL ? "murder" : "pickpocketing";
		g_message("brain: crime: %s; %s then", error != NULL ? error->message : "no answer", pick);
	}
	judgments->crime = g_strdup(g_strcmp0(pick, "none") == 0 ? "" : pick);
}

/* --- fleeing --- */

static void
ask_flee(
	LfBrain            *self,
	const LfBrainFacts *facts,
	const LfBrainGoal  *goal,
	LfBrainJudgments   *judgments
){
	g_autoptr(LrgDecisionRequest) request = NULL;
	g_autoptr(LrgJudgments) answer = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *question = NULL;

	judgments->flee = -1.0;
	if (facts->god_mode || facts->n_foes == 0 || facts->health >= 0.5 || facts->space == LF_SPACE_EXTERIOR)
		return;
	request = new_request(facts, goal);
	question = g_strdup_printf(FLEE_QUESTION, facts->level, (gint)(facts->health * 100.0));
	if (!lrg_decision_request_add_noul(request, "flee", question,
	                                   "the foes outnumber or outlevel a wounded player",
	                                   "the player can win this fight", &error))
		return;
	answer = lf_brain_ask_sync(self, "flee", request, &error);
	if (answer != NULL)
		judgments->flee = lrg_judgments_get_noul(answer, "flee");
}

/* --- a spell for a foe blades do not hurt --- */

#define SPELL_QUESTION \
	"In The Elder Scrolls II: Daggerfall the player fights a %s that weapons do not hurt. Which of the " \
	"player's spells harms it? Pick none when no spell of the list does damage."

static void
ask_spell(
	LfBrain            *self,
	const LfBrainFacts *facts,
	const LfBrainGoal  *goal,
	LfBrainJudgments   *judgments
){
	g_autoptr(LrgDecisionRequest) request = NULL;
	g_autoptr(LrgJudgments) answer = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) options = NULL;
	g_autofree gchar *question = NULL;
	const LfBrainFoe *foe = &facts->foes[0];
	const gchar *pick;
	guint i;

	if (g_strcmp0(judgments->spell_foe, foe->name) == 0)
		return;
	g_free(judgments->spell_foe);
	g_free(judgments->spell);
	judgments->spell_foe = g_strdup(foe->name);
	judgments->spell = g_strdup("");
	if (facts->n_spells == 0)
		return;
	options = g_ptr_array_new();
	for (i = 0; i < facts->n_spells; i++)
		if (!g_ptr_array_find_with_equal_func(options, facts->spells[i].name, g_str_equal, NULL))
			g_ptr_array_add(options, (gpointer)facts->spells[i].name);
	g_ptr_array_add(options, (gpointer)"none");
	g_ptr_array_add(options, NULL);
	request = new_request(facts, goal);
	question = g_strdup_printf(SPELL_QUESTION, foe->name);
	if (!lrg_decision_request_add_choice(request, "spell", question, (const gchar * const *)options->pdata,
	                                     NULL, &error)) {
		g_warning("brain: spell: %s", error->message);
		return;
	}
	answer = lf_brain_ask_sync(self, "spell", request, &error);
	pick = answer != NULL ? lrg_judgments_get_choice(answer, "spell") : NULL;
	/* no answer (the provider refused: out of credits): the cheapest
	 * spell that hurts a foe (Jev's own answers named Shock for an Imp,
	 * a Werewolf and a Mage; without one, r195's fists never beat
	 * Hircine's wereboar) */
	if (pick == NULL) {
		gint cheapest = G_MAXINT;

		for (i = 0; i < facts->n_spells; i++)
			if (facts->spells[i].harms && facts->spells[i].cost < cheapest) {
				cheapest = facts->spells[i].cost;
				pick = facts->spells[i].name;
			}
		g_message("brain: spell: %s; %s then", error != NULL ? error->message : "no answer",
		          pick != NULL ? pick : "none");
	}
	if (pick != NULL && g_strcmp0(pick, "none") != 0) {
		g_free(judgments->spell);
		judgments->spell = g_strdup(pick);
	}
	g_message("brain: a spell for %s: %s", foe->name, *judgments->spell != '\0' ? judgments->spell : "none");
}

/* --- the objective to play next --- */

#define OBJECTIVE_QUESTION \
	"In The Elder Scrolls II: Daggerfall the player is on the quest \"%s\".%s%s Its open objectives " \
	"are listed. Which one should the player do next? A quest's work (a foe to kill, an item to find, " \
	"a person to see) usually comes before returning to the one who gave the work."

/* the target of @quest's objective whose text is @text, "" without */
static const gchar *
objective_target(
	const LfBrainQuest *quest,
	const gchar        *text
){
	guint i;

	for (i = 0; i < quest->n_objs; i++)
		if (g_strcmp0(quest->objs[i].text, text) == 0)
			return quest->objs[i].target;
	return "";
}

/* the last quest message the player read names @target (a person, a place) */
static gboolean
named_in_message(
	LfBrain     *self,
	const gchar *target
){
	const gchar *message = lf_brain_get_last_message(self);

	return target != NULL && strlen(target) >= 3 && message != NULL && strstr(message, target) != NULL;
}

static void
ask_objective(
	LfBrain            *self,
	const LfBrainFacts *facts,
	const LfBrainGoal  *goal,
	const LfBrainQuest *quest,
	LfBrainJudgments   *judgments
){
	g_autoptr(LrgDecisionRequest) request = NULL;
	g_autoptr(LrgJudgments) answer = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) options = NULL;
	g_autoptr(GString) signature = NULL;
	g_autofree gchar *question = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *sig_key = NULL;
	const LfBrainMemory *memory = lf_brain_get_memory(self);
	const gchar *pick;
	guint pass;
	guint i;

	options = g_ptr_array_new();
	signature = g_string_new(NULL);
	/* an objective stalled on LF_BRAIN_STALLS_SWITCH times (time let pass
	 * for it and nothing moved: a queen talked to whose talk opens nothing
	 * yet) is left out while another is open; the list changed, the model
	 * is asked again */
	for (pass = 0; pass < 2 && options->len < 2; pass++) {
		g_ptr_array_set_size(options, 0);
		g_string_truncate(signature, 0);
		for (i = 0; i < quest->n_objs; i++) {
			g_autofree gchar *stall_key = g_strdup_printf("stall:%s", quest->objs[i].text);

			/* a delivery without its item is no step to take yet (it
			 * left Helseth's "meet me tomorrow" for a parchment he had
			 * not given) */
			if (!quest->objs[i].sited || quest->objs[i].undone || quest->objs[i].taken ||
			    g_ptr_array_find_with_equal_func(options, quest->objs[i].text, g_str_equal, NULL))
				continue;
			/* (only S0000999's list of the courts, whose objectives stand
			 * alone: a chapter's steps go in their order, and a run left
			 * Nulfaga for Queen Aubk-i, whose talk before Nulfaga's is
			 * cleared, 110 times) */
			if (pass == 0 && memory != NULL && g_strcmp0(quest->quest, "S0000999") == 0 &&
			    GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, stall_key)) >= LF_BRAIN_STALLS_SWITCH)
				continue;
			g_ptr_array_add(options, (gpointer)quest->objs[i].text);
			/* the stalls too: a court stalled on again asks again (the
			 * list alone stays the same once every court has stalled) */
			g_string_append_printf(signature, "%s %u\n", quest->objs[i].text,
			                       memory != NULL ?
			                       GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, stall_key)) : 0);
		}
		/* one left: it is the pick, no question */
		if (pass == 0 && options->len == 1 && quest->n_objs > 1) {
			key = g_strdup_printf("%" G_GUINT64_FORMAT, quest->uid);
			g_hash_table_replace(judgments->picks, g_strdup(key), g_strdup(g_ptr_array_index(options, 0)));
			return;
		}
	}
	if (options->len < 2)
		return;
	/* the targets the last message read names (a letter's "see the
	 * apothecary"): they join the set, so a letter read picks again */
	for (i = 0; i < options->len; i++) {
		const gchar *target = objective_target(quest, g_ptr_array_index(options, i));

		if (named_in_message(self, target))
			g_string_append_printf(signature, "named %s\n", target);
	}
	/* asked once per set of open objectives */
	key = g_strdup_printf("%" G_GUINT64_FORMAT, quest->uid);
	sig_key = g_strdup_printf("sig:%" G_GUINT64_FORMAT, quest->uid);
	if (g_strcmp0(g_hash_table_lookup(judgments->picks, sig_key), signature->str) == 0)
		return;
	g_hash_table_replace(judgments->picks, g_strdup(sig_key), g_strdup(signature->str));
	g_ptr_array_add(options, NULL);
	request = new_request(facts, goal);
	question = g_strdup_printf(OBJECTIVE_QUESTION, quest->title, *quest->journal != '\0' ? " Its journal: " : "",
	                           quest->journal);
	if (!lrg_decision_request_add_choice(request, "next", question, (const gchar * const *)options->pdata, NULL,
	                                     &error)) {
		g_warning("brain: objective: %s", error->message);
		return;
	}
	answer = lf_brain_ask_sync(self, "objective", request, &error);
	pick = answer != NULL ? lrg_judgments_get_choice(answer, "next") : NULL;
	/* no answer (the provider refused: out of credits, r187): the open
	 * objective stalled on least, the list's first of those, so S0000999's
	 * courts are tried in turn and come round again (the ranking alone
	 * took Lhotun every time and the story waited on Medora; the list's
	 * first alone, once every court had stalled, never went back to
	 * Medora when her powder was ready, r188) */
	if (pick == NULL) {
		guint least = G_MAXUINT;
		gboolean named = FALSE;

		/* ... and among those, one whose person or place the last
		 * message read names (the Dark Brotherhood's letter sends the
		 * player to its apothecary first: r196's run spoke with
		 * Andyrick, listed first, and its assassins came) */
		for (i = 0; options->pdata[i] != NULL; i++) {
			g_autofree gchar *stall_key = g_strdup_printf("stall:%s", (const gchar *)options->pdata[i]);
			guint stalls = memory != NULL ?
			               GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, stall_key)) : 0;
			gboolean in_message = named_in_message(self, objective_target(quest, options->pdata[i]));

			if (stalls < least || (stalls == least && in_message && !named)) {
				least = stalls;
				pick = options->pdata[i];
				named = in_message;
			}
		}
		g_message("brain: objective: %s; the open one stalled on least then ('%s')",
		          error != NULL ? error->message : "no answer", pick);
	}
	g_hash_table_replace(judgments->picks, g_strdup(key), g_strdup(pick));
	g_message("brain: %s: next '%s'", quest->title, pick);
}

/* --- a question waiting for a typed answer --- */

#define REPLY_QUESTION \
	"In The Elder Scrolls II: Daggerfall the game asks the player this and waits for a typed answer:\n\n" \
	"%s\n\nThe player's goal is: %s. Which answer should the player type?"

static void
ask_reply(
	LfBrain            *self,
	LfSession          *session,
	const LfBrainFacts *facts,
	const LfBrainGoal  *goal,
	LfBrainJudgments   *judgments
){
	g_autoptr(LrgDecisionRequest) request = NULL;
	g_autoptr(LrgJudgments) answer = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) options = NULL;
	g_autofree gchar *question = NULL;
	g_autofree gchar *words = NULL;
	LfMainQuest *main_quest;
	const gchar * const *accepted;
	const gchar *pick;
	guint i;

	if (g_strcmp0(judgments->answer_for, facts->question) == 0 && judgments->answer != NULL)
		return;
	/* a new question: the answers refused for the last one do not count */
	if (g_strcmp0(judgments->answer_for, facts->question) != 0 && judgments->wrong != NULL)
		g_ptr_array_set_size(judgments->wrong, 0);
	/* the options: what the game would take, else a plain yes and no
	 * (a guard's terms are agreed to or not) */
	options = g_ptr_array_new_with_free_func(g_free);
	main_quest = lf_session_get_main_quest(session);
	accepted = main_quest != NULL ? lf_main_quest_get_answers(main_quest) : NULL;
	for (i = 0; accepted != NULL && accepted[i] != NULL; i++)
		if (*accepted[i] != '\0' && !g_ptr_array_find_with_equal_func(options, accepted[i], g_str_equal, NULL))
			g_ptr_array_add(options, g_strdup(accepted[i]));
	/* a plain yes and no only where the game names no answer of its own
	 * (a riddle's answers stand alone: Shedungent's door was told "Yes",
	 * then "No", before its "shut up") */
	if (options->len == 0) {
		g_ptr_array_add(options, g_strdup("Yes"));
		g_ptr_array_add(options, g_strdup("No"));
	}
	/* the answers the game refused for this question: not again */
	for (i = 0; judgments->wrong != NULL && i < judgments->wrong->len; i++) {
		guint at;

		if (options->len > 1 &&
		    g_ptr_array_find_with_equal_func(options, g_ptr_array_index(judgments->wrong, i), g_str_equal, &at))
			g_ptr_array_remove_index(options, at);
	}
	g_ptr_array_add(options, NULL);
	request = new_request(facts, goal);
	words = goal_words(goal);
	question = g_strdup_printf(REPLY_QUESTION, facts->question, words);
	g_free(judgments->answer_for);
	judgments->answer_for = g_strdup(facts->question);
	g_clear_pointer(&judgments->answer, g_free);
	if (lrg_decision_request_add_choice(request, "answer", question, (const gchar * const *)options->pdata, NULL,
	                                    &error))
		answer = lf_brain_ask_sync(self, "reply", request, &error);
	pick = answer != NULL ? lrg_judgments_get_choice(answer, "answer") : NULL;
	judgments->answer = g_strdup(pick != NULL ? pick : (const gchar *)g_ptr_array_index(options, 0));
	g_message("brain: '%.60s...': %s", facts->question, judgments->answer);
}

gboolean
lf_brain_ask(
	LfBrain                *self,
	LrgDecisionBrain       *questions,
	const LfBrainFacts     *facts,
	const LfBrainGoal      *goal,
	LfBrainJudgments       *judgments
){
	(void)questions;
	if (facts->chargen)
		ask_class(self, facts, goal, judgments);
	if (facts->prompt)
		ask_prompt(self, facts, goal, judgments);
	if (facts->question[0] != '\0')
		ask_reply(self, lf_brain_get_session(self), facts, goal, judgments);
	if (lf_brain_goal_by_initiation(goal) && !facts->member && facts->goal_uid == 0)
		ask_crime(self, facts, goal, judgments);
	if (facts->n_foes > 0 && facts->foes[0].immune)
		ask_spell(self, facts, goal, judgments);
	{
		guint i;

		for (i = 0; i < facts->n_quests; i++)
			ask_objective(self, facts, goal, &facts->quests[i], judgments);
	}
	if (facts->n_foes > 0)
		ask_flee(self, facts, goal, judgments);
	return FALSE;
}

gdouble
lf_brain_ask_offer(
	LfBrain            *self,
	const LfBrainFacts *facts,
	const LfBrainGoal  *goal,
	const gchar        *offer
){
	g_autoptr(LrgDecisionRequest) request = NULL;
	g_autoptr(LrgJudgments) answer = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *question = NULL;
	g_autofree gchar *words = NULL;
	gdouble yes;

	request = new_request(facts, goal);
	words = goal_words(goal);
	question = g_strdup_printf(OFFER_QUESTION, goal->name != NULL ? goal->name : "a guild", offer, words);
	if (!lrg_decision_request_add_noul(request, "take", question,
	                                   "the work is the guild's own and the goal is to play it",
	                                   "the work works against the goal", &error))
		return 1.0;
	answer = lf_brain_ask_sync(self, "offer", request, &error);
	yes = answer != NULL ? lrg_judgments_get_noul(answer, "take") : -1.0;
	return yes < 0.0 ? 1.0 : yes;
}
