/*
 * lf-brain-sense.c - what the brain sees
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M24.  lf_brain_sense() fills #LfBrainFacts from what a player sees on
 * the screen: the vitals and the purse, the place and the hour, the foes
 * and the bodies near (the targeting's units, the loot system's
 * containers: what the nearby observer of the control layer lists), the
 * prompt a quest raised, the quest log the player reads (the guidance's
 * rows: each quest's newest journal step, its first objective and the
 * waypoint to it), the letters carried and not read, and for the goal's
 * guild: membership, rank, the hall and its hours.  Nothing here reads a
 * quest's tasks or its resources' internals (lf.test.quest_describe() is
 * the certification's, not the player's).
 *
 * lf_brain_facts_to_json() writes the facts as the state the decision
 * model reads.
 */

#include "brain/lf-brain-private.h"

#include <math.h>
#include <string.h>

#include "scripting/lf-script-api-private.h"

void
lf_brain_facts_clear(LfBrainFacts *facts)
{
	guint i;

	g_free(facts->location);
	g_free(facts->region);
	g_free(facts->name);
	g_free(facts->class_name);
	g_free(facts->prompt_quest);
	g_free(facts->prompt_text);
	g_free(facts->message);
	g_free(facts->ending);
	for (i = 0; i < facts->n_quests; i++) {
		LfBrainQuest *quest = &facts->quests[i];

		g_free(quest->quest);
		g_free(quest->title);
		g_free(quest->journal);
		g_free(quest->objective);
		g_free(quest->target);
		g_free(quest->task);
		g_free(quest->label);
	}
	memset(facts, 0, sizeof *facts);
}

/* =========================================================================
 * Around the player
 * ========================================================================= */

static gfloat
distance_to(
	const gfloat *a,
	const gfloat *b
){
	gfloat dx = a[0] - b[0];
	gfloat dy = a[1] - b[1];
	gfloat dz = a[2] - b[2];

	return sqrtf(dx * dx + dy * dy + dz * dz);
}

/*
 * weapon_has_no_effect:
 * The weapon in hand does not hurt @unit: its kind needs a metal the
 * weapon is not made of (a werewolf, a ghost: silver or better), what a
 * player learns from the blow that has no effect (DFU MinMetalToHit,
 * lf_formulas_calculate_attack()).  Fists need no metal.
 */
static gboolean
weapon_has_no_effect(
	LfSession          *session,
	const LfTargetUnit *unit
){
	LfEntityManager *entities;
	const LfMobileEnemy *mobile;
	LfEquipTable *table;
	LfPlayer *player;
	LfEntity *foe;
	LfItem *weapon;
	LfMelee *melee;

	if (unit->kind != LF_TARGET_KIND_ENTITY)
		return FALSE;
	entities = lf_session_get_entities(session);
	foe = entities != NULL ? lf_entity_manager_find(entities, unit->id) : NULL;
	if (foe == NULL || !LF_IS_ENEMY(foe))
		return FALSE;
	mobile = lf_enemy_get_definition(LF_ENEMY(foe));
	if (mobile == NULL || mobile->min_metal_to_hit == 0)
		return FALSE;
	/* the weapon the swings use (the hand in use, a dual wield's); with
	 * the weapon sheathed, the right hand's, which a swing draws */
	melee = lf_session_get_melee(session);
	weapon = melee != NULL ? lf_melee_get_weapon(melee) : NULL;
	player = lf_session_get_player(session);
	table = player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL;
	if (weapon == NULL && table != NULL)
		weapon = lf_equip_table_get_item(table, LF_EQUIP_SLOT_RIGHT_HAND);
	if (weapon == NULL)
		return FALSE;
	return (gint)mobile->min_metal_to_hit > MAX(lf_item_get_material(weapon), 0);
}

/* the material @unit's kind needs to be hurt (MinMetalToHit), 0 any */
static gint
foe_min_metal(
	LfSession          *session,
	const LfTargetUnit *unit
){
	LfEntityManager *entities;
	LfEntity *foe;
	const LfMobileEnemy *mobile;

	if (unit->kind != LF_TARGET_KIND_ENTITY)
		return 0;
	entities = lf_session_get_entities(session);
	foe = entities != NULL ? lf_entity_manager_find(entities, unit->id) : NULL;
	if (foe == NULL || !LF_IS_ENEMY(foe))
		return 0;
	mobile = lf_enemy_get_definition(LF_ENEMY(foe));
	return mobile != NULL ? (gint)mobile->min_metal_to_hit : 0;
}

/* the living hostile units within the fight radius, nearest first */
static void
sense_foes(
	LfSession           *session,
	const LfBrainMemory *memory,
	LfBrainFacts        *facts
){
	g_autoptr(GPtrArray) units = NULL;
	LfTargeting *targeting;
	gfloat feet[3];
	guint i;

	lf_session_get_player_position(session, feet);
	targeting = lf_targeting_attach(session);
	if (targeting == NULL)
		return;
	units = lf_targeting_list_units(targeting);
	for (i = 0; units != NULL && i < units->len; i++) {
		LfTargetUnit *unit = g_ptr_array_index(units, i);
		gboolean immune = FALSE;
		gfloat d;
		guint at;

		if (unit->kind == LF_TARGET_KIND_NPC)
			facts->n_people++;
		if (unit->kind == LF_TARGET_KIND_ENTITY && unit->id == LF_ENTITY_PLAYER_LOAD_ID)
			continue;
		if (unit->reaction != LF_TARGET_REACTION_HOSTILE || unit->dead)
			continue;
		/* the town's guards are never fought (a blow at one is a new
		 * crime and another day in court): they are surrendered to */
		if (unit->kind == LF_TARGET_KIND_ENTITY) {
			LfEntityManager *manager = lf_session_get_entities(session);
			LfEntity *entity = manager != NULL ? lf_entity_manager_find(manager, unit->id) : NULL;

			if (entity != NULL && lf_entity_get_team(entity) == LF_MOBILE_TEAM_CITY_WATCH)
				continue;
		}
		/* a foe a fight could not reach is left alone */
		{
			g_autofree gchar *key = g_strdup_printf("%" G_GUINT64_FORMAT, unit->id);

			const gint64 *until = unit->name != NULL ? g_hash_table_lookup(memory->avoid_names, unit->name) : NULL;

			const gint64 *never = unit->name != NULL ? g_hash_table_lookup(memory->untouchable, unit->name) : NULL;

			/* trips refused by foes about: none is left alone any more,
			 * but each is fought once (one that fight did not beat, out
			 * of reach, is left alone again until a trip is made) */
			if (memory->trips_blocked >= LF_BRAIN_TRIP_BLOCKED && g_hash_table_contains(memory->blocked_fought, key))
				continue;
			if (memory->trips_blocked < LF_BRAIN_TRIP_BLOCKED) {
				if (g_hash_table_contains(memory->avoid, key))
					continue;
				/* neither blades nor fists hurt its kind: left alone a while */
				if (never != NULL && *never > facts->game_seconds)
					continue;
			}
			immune = (until != NULL && *until > facts->game_seconds) || weapon_has_no_effect(session, unit);
			/* the material its kind needs, when the weapon is not it */
			if (weapon_has_no_effect(session, unit))
				facts->need_metal = MAX(facts->need_metal, foe_min_metal(session, unit));
		}
		d = distance_to(unit->position, feet);
		if ((gdouble)d > (memory->trips_blocked >= LF_BRAIN_TRIP_BLOCKED ? LF_TRAVEL_ENEMY_RANGE : LF_BRAIN_FIGHT_RADIUS))
			continue;
		/* insertion by distance into the first LF_BRAIN_MAX_FOES, the
		 * foes blades hurt before those they do not */
		at = facts->n_foes;
		while (at > 0 && (facts->foes[at - 1].immune > immune ||
		                  (facts->foes[at - 1].immune == immune && facts->foes[at - 1].distance > d)))
			at--;
		if (at >= LF_BRAIN_MAX_FOES)
			continue;
		if (facts->n_foes < LF_BRAIN_MAX_FOES)
			facts->n_foes++;
		memmove(&facts->foes[at + 1], &facts->foes[at],
		        (facts->n_foes - 1 - at) * sizeof facts->foes[0]);
		facts->foes[at].id = (gint64)unit->id;
		g_strlcpy(facts->foes[at].name, unit->name != NULL ? unit->name : "a foe", sizeof facts->foes[at].name);
		facts->foes[at].distance = d;
		facts->foes[at].level = unit->level;
		facts->foes[at].immune = immune;
	}
}

/* the bodies and treasure piles with something in them, near */
static void
sense_loot(
	LfSession    *session,
	LfBrainFacts *facts
){
	LfLootSystem *loot;
	gfloat feet[3];
	guint i;

	facts->nearest_loot = -1.0f;
	loot = lf_session_get_loot(session);
	if (loot == NULL)
		return;
	lf_session_get_player_position(session, feet);
	for (i = 0; i < lf_loot_system_get_count(loot); i++) {
		LfContainer *container = lf_loot_system_get_container(loot, i);
		LfContainerKind kind;
		LfItemCollection *items;
		gfloat position[3];
		gfloat d;

		if (container == NULL)
			continue;
		kind = lf_container_get_kind(container);
		if (kind != LF_CONTAINER_KIND_CORPSE && kind != LF_CONTAINER_KIND_RANDOM_TREASURE)
			continue;
		items = lf_container_get_items(container);
		if (items == NULL || lf_item_collection_get_count(items) == 0)
			continue;
		lf_container_get_position(container, position);
		d = distance_to(position, feet);
		if ((gdouble)d > LF_BRAIN_LOOT_RADIUS)
			continue;
		facts->n_loot++;
		if (facts->nearest_loot < 0.0f || d < facts->nearest_loot)
			facts->nearest_loot = d;
	}
}

/* the spellbook and the magicka */
static void
sense_spells(
	LfSession    *session,
	LfBrainFacts *facts
){
	LfPlayer *player = lf_session_get_player(session);
	LfSpellbook *book;
	guint i;

	if (player == NULL)
		return;
	facts->magicka_points = lf_entity_get_magicka(LF_ENTITY(player));
	book = lf_entity_get_spellbook(LF_ENTITY(player));
	for (i = 0; book != NULL && i < lf_spellbook_get_count(book) && facts->n_spells < LF_BRAIN_MAX_SPELLS; i++) {
		LfEffectBundleSettings *spell = lf_spellbook_get_spell(book, i);

		if (spell == NULL || spell->name == NULL)
			continue;
		g_strlcpy(facts->spells[facts->n_spells].name, spell->name, sizeof facts->spells[0].name);
		facts->spells[facts->n_spells].cost = lf_player_actions_get_spell_cost(session, spell);
		/* a spell that hurts a foe: Damage-Health on anyone but the caster */
		if (spell->target != LF_EFFECT_TARGET_CASTER && spell->effects != NULL) {
			guint e;

			for (e = 0; e < spell->effects->len; e++) {
				LfEffectEntry *entry = g_ptr_array_index(spell->effects, e);

				if (entry != NULL && g_strcmp0(entry->key, "Damage-Health") == 0)
					facts->spells[facts->n_spells].harms = TRUE;
			}
		}
		facts->n_spells++;
	}
}

/* =========================================================================
 * The quest log
 * ========================================================================= */

/* a row of the log the facts always hold: the goal's run, the story's */
static gboolean
sense_quest_kept(
	const LfQuestLogItem *row,
	guint64               goal_uid
){
	if (goal_uid != 0 && row->uid == goal_uid)
		return TRUE;
	return row->quest != NULL && (row->quest[0] == 'S' || row->quest[0] == '_');
}

/*
 * quest_foe_metal:
 * The material the foe of @objective needs to be hurt (its kind's
 * MinMetalToHit), 0 for any other objective or a kind any blade hurts.
 * Known from the log before the foe is met: Hircine's wereboar wants
 * silver, and a run that met it with iron swung 1520 times and missed
 * (r195) while the quest's clock ran out.
 */
static gint
quest_foe_metal(
	LfSession              *session,
	guint64                 uid,
	const LfQuestObjective *objective
){
	const LfQuestResource *resource;
	const LfMobileEnemy *mobile;
	LfQuestMachine *machine;
	LfEnemyCatalog *catalog;
	LfQuest *quest;
	gint index;

	if (objective->resource == NULL ||
	    (objective->kind != LF_QUEST_OBJECTIVE_DEFEAT && objective->kind != LF_QUEST_OBJECTIVE_WOUND &&
	     objective->kind != LF_QUEST_OBJECTIVE_FIND_FOE))
		return 0;
	machine = lf_session_get_quest_machine(session);
	catalog = lf_session_get_enemies(session);
	quest = machine != NULL ? lf_quest_machine_get_quest(machine, uid) : NULL;
	if (quest == NULL || catalog == NULL)
		return 0;
	index = lf_quest_find_resource(quest, objective->resource);
	if (index < 0)
		return 0;
	resource = lf_quest_get_resource(quest, (guint)index);
	if (resource == NULL || resource->kind != LF_QUEST_RESOURCE_FOE)
		return 0;
	mobile = lf_enemy_catalog_lookup(catalog, resource->foe_type);
	return mobile != NULL ? MAX(mobile->min_metal_to_hit, 0) : 0;
}

/*
 * nearest_town:
 * The city (when @cities), town or village nearest the player's map
 * pixel, of a region whose legal reputation is at least @min_legal
 * (G_MININT: any), not found weaponless when @memory is given; written
 * to @name and @region.  FALSE when none.
 */
static gboolean
nearest_town(
	LfSession           *session,
	const LfBrainFacts  *facts,
	gboolean             cities,
	gint                 min_legal,
	const LfBrainMemory *memory,
	gchar               *name,
	gsize                name_size,
	gchar               *region,
	gsize                region_size
){
	LfCrimeSystem *crime = lf_session_get_crime(session);
	LfWorld *world = lf_session_get_world(session);
	LfMapsFile *maps = world != NULL ? lf_world_get_maps(world) : NULL;
	gint64 best_d = G_MAXINT64;
	guint r;
	guint i;

	if (maps == NULL || facts->map_x < 0 || facts->map_y < 0)
		return FALSE;
	for (r = 0; r < lf_maps_file_get_region_count(maps); r++) {
		g_autoptr(LfRegion) one = NULL;

		if (min_legal != G_MININT &&
		    (crime == NULL || r >= LF_REGION_COUNT ||
		     lf_crime_system_get_legal_reputation(crime, (gint)r) < min_legal))
			continue;
		one = lf_maps_file_get_region(maps, r, NULL);
		for (i = 0; one != NULL && i < lf_region_get_location_count(one); i++) {
			const LfLocationSummary *summary = lf_region_get_location(one, i);
			gint64 dx;
			gint64 dy;
			gint64 d;

			if (summary == NULL || summary->name == NULL ||
			    !((cities && summary->location_type == LF_LOCATION_TYPE_TOWN_CITY) ||
			      summary->location_type == LF_LOCATION_TYPE_TOWN_HAMLET ||
			      summary->location_type == LF_LOCATION_TYPE_TOWN_VILLAGE))
				continue;
			if (memory != NULL) {
				g_autofree gchar *key = g_strdup_printf("weaponless:%s", summary->name);

				if (g_hash_table_contains(memory->bare_tries, key))
					continue;
			}
			dx = summary->map_pixel_x - facts->map_x;
			dy = summary->map_pixel_y - facts->map_y;
			d = dx * dx + dy * dy;
			if (d < best_d) {
				best_d = d;
				g_strlcpy(name, summary->name, name_size);
				g_strlcpy(region, lf_region_get_name(one), region_size);
			}
		}
	}
	return best_d != G_MAXINT64;
}

/*
 * sense_shop_town:
 * The nearest city, town or village to the player's map pixel whose
 * shops were not found without the metal yet ("weaponless:" in the
 * memory): where a weapon for a quest's foe is bought on the way (a
 * coven is no town; the great cities lie days away and the quest's
 * clock runs).
 */
static void
sense_shop_town(
	LfSession           *session,
	const LfBrainMemory *memory,
	LfBrainFacts        *facts
){
	(void)nearest_town(session, facts, TRUE, G_MININT, memory, facts->shop_town, sizeof facts->shop_town,
	                   facts->shop_town_region, sizeof facts->shop_town_region);
}

/*
 * sense_clean_town:
 * The legal reputation of the player's region, and, while a guild's
 * letter is waited for and the region's standing sends the watch (below
 * LF_BRAIN_LEGAL_WATCHED), the nearest city, town or village of a region
 * whose standing does not: the Dark Brotherhood's murders sank
 * Daggerfall's standing, its watch arrested the player for a criminal
 * conspiracy in every town of the region, and each court took days of
 * the initiation's clock (r196).  The letter waited for there sites the
 * initiation in that region too.
 */
static void
sense_clean_town(
	LfSession    *session,
	LfBrainFacts *facts
){
	LfCrimeSystem *crime = lf_session_get_crime(session);
	gint region;

	region = lf_crime_get_player_region(session);
	if (crime == NULL || region < 0)
		return;
	facts->legal_rep = lf_crime_system_get_legal_reputation(crime, region);
	/* the town is looked for only while a guild's letter is waited for */
	if (!facts->crime_letter || facts->legal_rep >= LF_BRAIN_LEGAL_WATCHED)
		return;
	(void)nearest_town(session, facts, TRUE, LF_BRAIN_LEGAL_WATCHED, NULL, facts->clean_town,
	                   sizeof facts->clean_town, facts->clean_town_region, sizeof facts->clean_town_region);
}

static void
sense_quests(
	LfBrain      *self,
	LfSession    *session,
	LfBrainFacts *facts
){
	g_autoptr(GPtrArray) rows = NULL;
	const LfBrainJudgments *judgments = lf_brain_get_judgments(self);
	LfBrainMemory *memory = lf_brain_get_memory(self);
	LfQuestGuidance *guidance;
	guint kept = 0;
	guint i;

	guidance = lf_quest_guidance_attach(session);
	if (guidance == NULL)
		return;
	facts->focus = lf_quest_guidance_get_focus(guidance);
	rows = lf_quest_guidance_list(guidance, LF_QUEST_LOG_FILTER_ACTIVE, LF_QUEST_LOG_SORT_STARTED, NULL);
	/* a log longer than the facts hold keeps the goal's run and the
	 * story's quests (S..., _...); the others fill what is left in the
	 * log's order (a run with 327 guild runs open lost its newest one
	 * past the twelfth row and asked the guild for work, again and
	 * again) */
	if (rows != NULL)
		for (i = 0; i < rows->len; i++)
			if (sense_quest_kept(g_ptr_array_index(rows, i), memory->goal_uid))
				kept++;
	for (i = 0; rows != NULL && i < rows->len && facts->n_quests < LF_BRAIN_MAX_QUESTS; i++) {
		LfQuestLogItem *row = g_ptr_array_index(rows, i);
		LfBrainQuest *quest;
		g_autoptr(LfQuestWaypoint) waypoint = NULL;
		guint j;

		if (sense_quest_kept(row, memory->goal_uid))
			kept--;
		else if (facts->n_quests + MIN(kept, LF_BRAIN_MAX_QUESTS) >= LF_BRAIN_MAX_QUESTS)
			continue;
		quest = &facts->quests[facts->n_quests++];

		quest->uid = row->uid;
		quest->quest = g_strdup(row->quest != NULL ? row->quest : "");
		quest->title = g_strdup(row->title != NULL ? row->title : quest->quest);
		quest->journal = g_strdup(row->journal != NULL ? lf_quest_journal_without_date(row->journal) : "");
		quest->distance = -1.0f;
		quest->map_x = -1;
		quest->map_y = -1;
		quest->n_objectives = row->objectives != NULL ? (gint)row->objectives->len : 0;
		if (quest->n_objectives > 0) {
			LfQuestObjective *objective = g_ptr_array_index(row->objectives, 0);

			quest->has_objective = TRUE;
			quest->kind = objective->kind;
			quest->objective = g_strdup(objective->text != NULL ? objective->text : "");
			quest->target = g_strdup(objective->target_name != NULL ? objective->target_name : "");
			quest->task = g_strdup(objective->task != NULL ? objective->task : "");
			quest->carried = objective->carried;
		} else {
			quest->objective = g_strdup("");
			quest->target = g_strdup("");
			quest->task = g_strdup("");
		}
		/* every objective; the one to play next is chosen for the waypoint */
		for (j = 0; row->objectives != NULL && j < row->objectives->len && quest->n_objs < LF_BRAIN_MAX_OBJECTIVES; j++) {
			LfQuestObjective *objective = g_ptr_array_index(row->objectives, j);
			LfBrainObjective *mine = &quest->objs[quest->n_objs++];

			mine->kind = objective->kind;
			g_strlcpy(mine->text, objective->text != NULL ? objective->text : "", sizeof mine->text);
			g_strlcpy(mine->target, objective->target_name != NULL ? objective->target_name : "", sizeof mine->target);
			mine->sited = objective->site.site_kind != LF_QUEST_SITE_NONE;
			mine->total = objective->total;
			mine->undone = objective->kind == LF_QUEST_OBJECTIVE_DELIVER && !objective->carried;
		}
		for (j = 0; row->objectives != NULL && j < row->objectives->len; j++) {
			LfQuestObjective *objective = g_ptr_array_index(row->objectives, j);

			if (objective->kind == LF_QUEST_OBJECTIVE_DELIVER && objective->carried)
				quest->holds_item = TRUE;
			facts->quest_foe_metal = MAX(facts->quest_foe_metal, quest_foe_metal(session, row->uid, objective));
		}
		/* deliveries of one item to several people are choices, not a
		 * list: one of them gone from the log while the item is still
		 * carried was made, and the others are never made (S0000015's
		 * diary went to Queen Barenziah, which lifts the curse, then on
		 * to Medora, Akorithi and Aubk-i, whose turn ends the chapter
		 * without the curse lifted, and the story stopped) */
		{
			g_autofree gchar *count_key = g_strdup_printf("deliveries:%" G_GUINT64_FORMAT, row->uid);
			g_autofree gchar *made_key = g_strdup_printf("delivered:%" G_GUINT64_FORMAT, row->uid);
			guint deliveries = 0;
			guint before;

			for (j = 0; j < quest->n_objs; j++)
				if (quest->objs[j].kind == LF_QUEST_OBJECTIVE_DELIVER)
					deliveries++;
			before = GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, count_key));
			if (quest->holds_item && before > deliveries && deliveries > 0 &&
			    !g_hash_table_contains(memory->asked, made_key)) {
				g_message("brain: %s: a delivery was made, the others (%u) are not", quest->title, deliveries);
				g_hash_table_add(memory->asked, g_strdup(made_key));
			}
			g_hash_table_replace(memory->bare_tries, g_steal_pointer(&count_key), GUINT_TO_POINTER(deliveries));
			if (g_hash_table_contains(memory->asked, made_key))
				for (j = 0; j < quest->n_objs; j++)
					if (quest->objs[j].kind == LF_QUEST_OBJECTIVE_DELIVER)
						quest->objs[j].taken = TRUE;
		}
		{
			g_autofree gchar *key = g_strdup_printf("%" G_GUINT64_FORMAT, row->uid);
			const gchar *pick = judgments != NULL && judgments->picks != NULL ?
			                    g_hash_table_lookup(judgments->picks, key) : NULL;
			gint chosen = lf_brain_pick_objective(quest, pick, memory->goal_uid == row->uid ? memory->questor : NULL);

			lf_quest_guidance_set_objective(guidance, row->uid, chosen >= 0 ? quest->objs[chosen].text : NULL);
			/* nothing left but deliveries already decided: nothing to do */
			if (chosen < 0 && quest->n_objs > 0) {
				gboolean all_taken = TRUE;

				for (j = 0; j < quest->n_objs; j++)
					if (!quest->objs[j].taken && quest->objs[j].sited)
						all_taken = FALSE;
				if (all_taken)
					quest->has_objective = FALSE;
			}
		}
		waypoint = lf_quest_guidance_get_waypoint(guidance, row->uid);
		/* the waypoint leads to the first objective with a site: that
		 * objective is the one to play (the first of all may have none) */
		if (waypoint != NULL && waypoint->objective != NULL && row->objectives != NULL) {
			for (j = 0; j < row->objectives->len; j++) {
				LfQuestObjective *objective = g_ptr_array_index(row->objectives, j);

				if (objective->kind != waypoint->kind || g_strcmp0(objective->text, waypoint->objective) != 0)
					continue;
				g_free(quest->objective);
				g_free(quest->target);
				g_free(quest->task);
				quest->kind = objective->kind;
				quest->objective = g_strdup(objective->text != NULL ? objective->text : "");
				quest->target = g_strdup(objective->target_name != NULL ? objective->target_name : "");
				quest->task = g_strdup(objective->task != NULL ? objective->task : "");
				quest->carried = objective->carried;
				break;
			}
		}
		/* a person in a building of this town whose doors are locked
		 * now (a guild hall by night to a low rank): its lock is never
		 * picked for a talk, time passes until it opens */
		if (waypoint != NULL && row->objectives != NULL &&
		    (quest->kind == LF_QUEST_OBJECTIVE_TALK_TO || quest->kind == LF_QUEST_OBJECTIVE_DELIVER)) {
			LfBuildingDirectory *buildings = lf_session_get_buildings(session);
			LfWorldTime *clock = lf_session_get_world_time(session);
			LfWorld *world = lf_session_get_world(session);
			gint map_x;
			gint map_y;

			for (j = 0; buildings != NULL && clock != NULL && world != NULL && j < row->objectives->len; j++) {
				LfQuestObjective *objective = g_ptr_array_index(row->objectives, j);

				if (g_strcmp0(objective->text, quest->objective) != 0)
					continue;
				if (objective->site.site_kind == LF_QUEST_SITE_BUILDING && objective->site.building >= 0 &&
				    lf_world_get_map_pixel(world, &map_x, &map_y) &&
				    map_x == objective->site.map_x && map_y == objective->site.map_y)
					quest->site_locked = lf_building_directory_is_door_locked(buildings,
						lf_session_get_hooks(session), objective->site.building, clock);
				break;
			}
		}
		if (waypoint != NULL) {
			quest->step = waypoint->step;
			quest->label = g_strdup(waypoint->label);
			quest->distance = waypoint->distance;
			quest->map_x = waypoint->map_x;
			quest->map_y = waypoint->map_y;
		}
	}
}

/* the quest items carried that were never read (a letter, a note) */
static void
sense_unread(
	LfBrain      *self,
	LfSession    *session,
	LfBrainFacts *facts
){
	LfQuestSessionWorld *quest_world;
	LfItemCollection *items;
	LfBrainMemory *memory;
	LfPlayer *player;
	guint i;

	quest_world = lf_session_get_quest_world(session);
	player = lf_session_get_player(session);
	if (quest_world == NULL || player == NULL)
		return;
	items = lf_entity_get_items(LF_ENTITY(player));
	memory = lf_brain_get_memory(self);
	for (i = 0; items != NULL && i < lf_item_collection_get_count(items) && facts->n_unread < 4; i++) {
		LfItem *item = lf_item_collection_get_item(items, i);
		g_autofree gchar *key = NULL;

		if (item == NULL || !lf_quest_session_world_is_quest_item(quest_world, item))
			continue;
		/* an item to be carried to someone is not opened: Helseth's
		 * courier watches the sealed parchment being used, and its
		 * delivery then turns Lord Castellian and his men on the player */
		if (lf_quest_session_world_is_delivery_item(quest_world, item))
			continue;
		key = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)lf_item_get_uid(item));
		if (g_hash_table_contains(memory->read, key))
			continue;
		facts->unread[facts->n_unread++] = (gint64)lf_item_get_uid(item);
	}
}

/* =========================================================================
 * The goal's guild
 * ========================================================================= */

/* the hall of @faction in this town (its key), else one whose name has @name */
static gint
hall_key(
	LfSession   *session,
	gint         faction,
	const gchar *name
){
	LfBuildingDirectory *buildings;
	g_autoptr(GPtrArray) owned = NULL;
	guint i;

	buildings = lf_session_get_buildings(session);
	if (buildings == NULL)
		return LF_BUILDING_KEY_NONE;
	if (faction > 0) {
		owned = lf_building_directory_find_by_faction(buildings, faction);
		for (i = 0; owned != NULL && i < owned->len; i++) {
			LfBuildingInfo *info = g_ptr_array_index(owned, i);

			if (info->building_type == LF_BUILDING_TYPE_GUILD_HALL ||
			    info->building_type == LF_BUILDING_TYPE_TEMPLE)
				return info->key;
		}
	}
	for (i = 0; name != NULL && i < lf_building_directory_get_count(buildings); i++) {
		const LfBuildingInfo *info = lf_building_directory_get_building(buildings, i);
		const gchar *display;

		if (info == NULL)
			continue;
		display = lf_building_directory_get_display_name(buildings, info->key);
		if (display != NULL && g_strrstr(display, name) != NULL)
			return info->key;
	}
	return LF_BUILDING_KEY_NONE;
}

/*
 * sense_pack_weapon:
 * Both hands empty (a new character: Daggerfall leaves the starting
 * weapon in the pack) and a melee weapon carried: the best of them, by
 * metal then by its most damage; 0 none.  A weapon the brain put away
 * itself (memory->stowed, a foe blades do not hurt) does not count.
 */
static void
sense_pack_weapon(
	LfSession           *session,
	const LfBrainMemory *memory,
	LfBrainFacts        *facts
){
	LfItemCollection *items;
	LfEquipTable *table;
	LfPlayer *player;
	gint best_material = -2;
	gint best_damage = -1;
	guint i;

	facts->pack_weapon = 0;
	facts->loot_value = 0;
	facts->beast_form = FALSE;
	facts->sun_burns = FALSE;
	facts->vampire = FALSE;
	player = lf_session_get_player(session);
	if (player == NULL)
		return;
	facts->encumbrance = lf_session_get_progression(session) != NULL ?
	                     lf_progression_get_encumbrance_ratio(lf_session_get_progression(session)) : 0.0;
	facts->full_moon = lf_session_get_world_time(session) != NULL &&
	                   (lf_world_time_get_lunar_phase(lf_session_get_world_time(session), TRUE) == LF_LUNAR_PHASE_FULL ||
	                    lf_world_time_get_lunar_phase(lf_session_get_world_time(session), FALSE) == LF_LUNAR_PHASE_FULL);
	facts->beast_form = lf_entity_get_effects(LF_ENTITY(player)) != NULL &&
	                    lf_curses_is_transformed(lf_entity_get_effects(LF_ENTITY(player)));
	facts->sun_burns = lf_entity_get_effects(LF_ENTITY(player)) != NULL &&
	                   lf_session_get_world_time(session) != NULL &&
	                   lf_curses_check_fast_travel(lf_entity_get_effects(LF_ENTITY(player)),
	                                               lf_session_get_world_time(session)) == LF_CURSE_REFUSAL_SUNLIGHT;
	facts->vampire = lf_entity_get_effects(LF_ENTITY(player)) != NULL &&
	                 lf_curses_get_curse(lf_entity_get_effects(LF_ENTITY(player))) == LF_CURSE_VAMPIRE;
	table = lf_entity_get_equipment(LF_ENTITY(player));
	/* the loot a store buys: weapons and armour carried and not worn
	 * (the weapon put away for a fist fight is kept), none stolen
	 * (lf_brain_sellable()) */
	items = lf_entity_get_items(LF_ENTITY(player));
	for (i = 0; table != NULL && items != NULL && i < lf_item_collection_get_count(items); i++) {
		LfItem *item = lf_item_collection_get_item(items, i);

		if (!lf_brain_sellable(session, item))
			continue;
		if (lf_equip_table_get_slot(table, item) != LF_EQUIP_SLOT_NONE ||
		    (guint64)lf_item_get_uid(item) == memory->stowed)
			continue;
		facts->loot_value += MAX(lf_item_get_value(item), 0);
	}
	if (memory->stowed != 0)
		return;
	/* a weapon in hand that a foe met does not feel (a wraith wants
	 * silver) while one that it does is carried: that one in hand (a run
	 * carried a silver battle axe, an elven mace and a mithril broadsword
	 * past a wraith that blocked every trip for days, trying to buy one) */
	if (table != NULL && memory->need_metal > 0 &&
	    (lf_equip_table_get_item(table, LF_EQUIP_SLOT_RIGHT_HAND) != NULL ||
	     lf_equip_table_get_item(table, LF_EQUIP_SLOT_LEFT_HAND) != NULL)) {
		LfItem *held = lf_equip_table_get_item(table, LF_EQUIP_SLOT_RIGHT_HAND);
		gint held_material = held != NULL && lf_item_is_weapon(held) ? lf_item_get_material(held) : -1;

		if (held_material >= memory->need_metal)
			return;
		for (i = 0; items != NULL && i < lf_item_collection_get_count(items); i++) {
			LfItem *item = lf_item_collection_get_item(items, i);
			g_autofree gchar *key = NULL;
			gint damage;

			if (item == NULL || !lf_item_is_weapon(item) || lf_item_get_weapon_type(item) == LF_WEAPON_TYPE_BOW ||
			    lf_item_get_material(item) < memory->need_metal ||
			    lf_equip_table_get_slot(table, item) != LF_EQUIP_SLOT_NONE)
				continue;
			key = g_strdup_printf("equip:%" G_GINT64_FORMAT, (gint64)lf_item_get_uid(item));
			if (g_hash_table_contains(memory->asked, key))
				continue;
			damage = lf_formulas_weapon_template_max_damage(lf_item_get_template_index(item));
			if (damage > best_damage) {
				best_damage = damage;
				facts->pack_weapon = (gint64)lf_item_get_uid(item);
			}
		}
		return;
	}
	if (table == NULL || lf_equip_table_get_item(table, LF_EQUIP_SLOT_RIGHT_HAND) != NULL ||
	    lf_equip_table_get_item(table, LF_EQUIP_SLOT_LEFT_HAND) != NULL)
		return;
	items = lf_entity_get_items(LF_ENTITY(player));
	for (i = 0; items != NULL && i < lf_item_collection_get_count(items); i++) {
		LfItem *item = lf_item_collection_get_item(items, i);
		g_autofree gchar *key = NULL;
		gint material;
		gint damage;

		if (item == NULL || !lf_item_is_weapon(item) || lf_item_get_weapon_type(item) == LF_WEAPON_TYPE_BOW)
			continue;
		key = g_strdup_printf("equip:%" G_GINT64_FORMAT, (gint64)lf_item_get_uid(item));
		if (g_hash_table_contains(memory->asked, key))
			continue;
		material = lf_item_get_material(item);
		damage = lf_formulas_weapon_template_max_damage(lf_item_get_template_index(item));
		if (material > best_material || (material == best_material && damage > best_damage)) {
			best_material = material;
			best_damage = damage;
			facts->pack_weapon = (gint64)lf_item_get_uid(item);
		}
	}
}

/*
 * sense_training:
 * The lesson a member could take at the guild: the lowest of the
 * class's primary and major skills the guild teaches, below the
 * trainer's cap (50), when the purse holds the price; -1 none.  Never
 * the one major skill lowest of the three: the level's sum leaves it
 * out (lf_player_get_level_up_skill_sum()), and a run took eighteen
 * lessons "toward level 5" without the level coming.
 */
static void
sense_training(
	LfSession    *session,
	LfBrainFacts *facts
){
	g_autoptr(GArray) taught = NULL;
	LfEconomy *economy;
	LfPlayer *player;
	LfCareer *career;
	gint best_value;
	gint lowest_major;
	guint at_lowest;
	guint i;
	guint j;

	facts->train_skill = -1;
	economy = lf_session_get_economy(session);
	player = lf_session_get_player(session);
	if (!facts->member || economy == NULL || player == NULL)
		return;
	career = lf_entity_get_career(LF_ENTITY(player));
	facts->train_price = lf_economy_get_trainer_price(economy, facts->faction);
	if (career == NULL || lf_entity_get_gold(LF_ENTITY(player)) < facts->train_price)
		return;
	taught = lf_economy_get_training_skills(economy, facts->faction);
	/* the lowest major skill, and how many share it */
	lowest_major = G_MAXINT;
	at_lowest = 0;
	for (i = 0; i < 3; i++) {
		gint value;

		if ((gint)career->major_skills[i] < 0 || (gint)career->major_skills[i] >= LF_SKILL_COUNT)
			continue;
		value = lf_entity_get_skill(LF_ENTITY(player), career->major_skills[i]);
		if (value < lowest_major) {
			lowest_major = value;
			at_lowest = 1;
		} else if (value == lowest_major) {
			at_lowest++;
		}
	}
	best_value = 50;
	for (i = 0; i < 6; i++) {
		LfSkill skill = i < 3 ? career->primary_skills[i] : career->major_skills[i - 3];
		gint value;

		if ((gint)skill < 0 || (gint)skill >= LF_SKILL_COUNT)
			continue;
		for (j = 0; j < taught->len && g_array_index(taught, gint, j) != (gint)skill; j++)
			;
		if (j == taught->len)
			continue;
		value = lf_entity_get_skill(LF_ENTITY(player), skill);
		/* (a major skill alone at the lowest does not count for the level) */
		if (i >= 3 && value == lowest_major && at_lowest == 1)
			continue;
		if (value < best_value) {
			best_value = value;
			facts->train_skill = (gint)skill;
		}
	}
}

static void
sense_guild(
	LfBrain           *self,
	LfSession         *session,
	const LfBrainGoal *goal,
	LfBrainFacts      *facts
){
	LfGuildManager *guilds;
	LfFactionTable *factions;
	LfBuildingDirectory *buildings;
	LfWorld *world;
	LfBuildingKey inside;
	guint32 letter;
	gint key;

	const gchar *name;

	(void)self;
	/* the goal's guild, or the main quest's level guild (lf-brain-decide.c
	 * level_stages()) */
	if (goal->kind == LF_BRAIN_GOAL_GUILD && goal->name != NULL)
		name = goal->name;
	else if (goal->kind == LF_BRAIN_GOAL_MAINQUEST || goal->kind == LF_BRAIN_GOAL_ENDING)
		name = "The Fighters Guild";
	else
		return;
	factions = lf_session_get_factions(session);
	guilds = lf_session_get_guilds(session);
	if (factions == NULL)
		return;
	facts->faction = lf_faction_table_find(factions, name);
	if (facts->faction <= 0) {
		facts->faction = 0;
		return;
	}
	facts->reputation = lf_faction_table_get_reputation(factions, facts->faction);
	if (guilds != NULL) {
		facts->member = lf_guild_manager_is_member(guilds, facts->faction);
		facts->rank = facts->member ? lf_guild_manager_get_rank(guilds, facts->faction) : -1;
		if (goal->kind == LF_BRAIN_GOAL_GUILD && lf_brain_goal_by_initiation(goal)) {
			facts->crime_tally = lf_guild_manager_get_crime_tally(guilds,
			                                                      g_strrstr(goal->name, "Thieves") != NULL,
			                                                      &letter);
			/* the guild means to write: its letter has a minute, or the tally is
			 * full (the certification's rule, cert.crime_step()) */
			/* the letter sent already (LF_GUILD_MANAGER_INVITE_SENT): no
			 * other comes */
			facts->invite_sent = facts->crime_tally == LF_GUILD_MANAGER_INVITE_SENT && letter == 0;
			facts->crime_letter = !facts->invite_sent && (letter > 0 || facts->crime_tally >= 100);
			/* the crimes are done in a town or village with no walls,
			 * whose edge a pursuit is walked out of (Daggerfall's walls
			 * held a run in until the guards came, and a court's
			 * sentence for murder was 226 days: the initiation's 30
			 * days ran out) */
			if (!facts->invite_sent && !facts->crime_letter)
				(void)nearest_town(session, facts, FALSE, G_MININT, NULL, facts->crime_town,
				                   sizeof facts->crime_town, facts->crime_town_region,
				                   sizeof facts->crime_town_region);
		}
	}

	sense_training(session, facts);
	{
		LfGuild *guild = guilds != NULL ? lf_guild_manager_get_guild(guilds, facts->faction) : NULL;

		facts->temple = guild != NULL && lf_guild_get_kind(guild) == LF_GUILD_KIND_TEMPLE;
	}

	/* the hall: inside it, and its hours */
	buildings = lf_session_get_buildings(session);
	key = hall_key(session, facts->faction, name);
	world = lf_session_get_world(session);
	if (world != NULL && lf_world_get_interior(world, &inside, NULL) && buildings != NULL) {
		gint here = lf_building_directory_make_key(inside.block_x, inside.block_y, inside.record);
		const LfBuildingInfo *info = lf_building_directory_lookup(buildings, here);
		const gchar *display = lf_building_directory_get_display_name(buildings, here);

		facts->in_hall = here == key || (info != NULL && info->faction_id == facts->faction) ||
		                 (display != NULL && g_strrstr(display, name) != NULL);
	}
	/* the town the player is in (its streets or a building) has the hall: a
	 * dungeon's location has none */
	facts->has_hall = key != LF_BUILDING_KEY_NONE && facts->space != LF_SPACE_DUNGEON;
	if (key != LF_BUILDING_KEY_NONE && buildings != NULL)
		facts->hall_open = lf_building_directory_is_open(buildings, key, lf_session_get_world_time(session));
	else
		facts->hall_open = facts->hour >= 11 && facts->hour < 22;
}

/* =========================================================================
 * A Daedra goal's coven
 * ========================================================================= */

/* the summoner of @prince: the Glenmoril Witches for Hircine (they always
 * summon him), else none the brain knows */
static gint
summoner_of(
	LfFactionTable *factions,
	const gchar    *prince
){
	if (prince != NULL && g_ascii_strcasecmp(prince, "Hircine") == 0)
		return lf_faction_table_find(factions, "The Glenmoril Witches");
	return 0;
}

static void
sense_coven(
	LfBrain           *self,
	LfSession         *session,
	const LfBrainGoal *goal,
	LfBrainFacts      *facts
){
	LfFactionTable *factions = lf_session_get_factions(session);
	const LfFactionData *faction;
	LfWorld *world = lf_session_get_world(session);
	LfMapsFile *maps;
	LfNpcManager *npcs;
	g_autoptr(LfRegion) region = NULL;
	gint64 best_d = G_MAXINT64;
	guint i;

	(void)self;
	if (goal->kind != LF_BRAIN_GOAL_DAEDRA || factions == NULL)
		return;
	facts->summoner = summoner_of(factions, goal->name);
	if (facts->summoner <= 0)
		return;
	faction = lf_faction_table_get_faction(factions, facts->summoner);
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	if (faction == NULL || maps == NULL)
		return;
	/* the coven of the summoner: a coven (an exterior location of type
	 * coven) named after the witches ("The Glenmoril Witches" keep the
	 * Glenmorial Coven), else the nearest coven of all */
	{
		const gchar *name = lf_faction_table_get_name(factions, facts->summoner);
		g_autofree gchar *stem = NULL;
		gboolean named_found = FALSE;
		guint r;

		if (name != NULL && g_str_has_prefix(name, "The "))
			name += 4;
		stem = name != NULL ? g_ascii_strdown(name, MIN(strlen(name), (gsize)6)) : g_strdup("");
		for (r = 0; r < lf_maps_file_get_region_count(maps); r++) {
			g_autoptr(LfRegion) one = lf_maps_file_get_region(maps, r, NULL);

			for (i = 0; one != NULL && i < lf_region_get_location_count(one); i++) {
				const LfLocationSummary *summary = lf_region_get_location(one, i);
				g_autofree gchar *lower = NULL;
				gboolean named;
				gint64 dx;
				gint64 dy;
				gint64 d;

				if (summary == NULL || summary->name == NULL || summary->location_type != LF_LOCATION_TYPE_COVEN)
					continue;
				lower = g_ascii_strdown(summary->name, -1);
				named = *stem != '\0' && strstr(lower, stem) != NULL;
				if (named_found && !named)
					continue;
				dx = facts->map_x >= 0 ? summary->map_pixel_x - facts->map_x : 0;
				dy = facts->map_y >= 0 ? summary->map_pixel_y - facts->map_y : 0;
				d = dx * dx + dy * dy;
				if ((named && !named_found) || d < best_d) {
					best_d = d;
					named_found = named_found || named;
					g_strlcpy(facts->coven, summary->name, sizeof facts->coven);
					g_strlcpy(facts->coven_region, lf_region_get_name(one), sizeof facts->coven_region);
				}
			}
		}
	}
	(void)region;
	/* a witch of the summoner's faction (or one of its own) in this space */
	npcs = lf_session_get_npcs(session);
	for (i = 0; npcs != NULL && i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc = lf_npc_manager_get_npc(npcs, i);
		gint id = npc != NULL ? lf_npc_get_faction_id(npc) : 0;

		if (id > 0 && (id == facts->summoner || lf_faction_table_get_parent(factions, id) == facts->summoner ||
		               lf_faction_table_get_faction_type(factions, id) == LF_FACTION_TYPE_WITCHES_COVEN)) {
			facts->witch = (gint64)lf_npc_get_load_id(npc);
			break;
		}
	}
}

/* =========================================================================
 * Questions and seals
 * ========================================================================= */

/* the question an action asked and waits for (joined lines) */
static void
sense_question(
	LfSession    *session,
	LfBrainFacts *facts
){
	LfMainQuest *main_quest = lf_session_get_main_quest(session);
	const gchar * const *lines = main_quest != NULL ? lf_main_quest_get_question(main_quest) : NULL;
	g_autofree gchar *text = NULL;

	if (lines == NULL || lines[0] == NULL)
		return;
	text = g_strjoinv(" ", (gchar **)lines);
	g_strlcpy(facts->question, g_strstrip(text), sizeof facts->question);
}

/* the chain from @object reaches a door that is locked now */
static gboolean
opens_locked_door(
	LfScene        *scene,
	LfActionSystem *actions,
	LfSceneObject  *object
){
	guint hops;

	for (hops = 0; object != NULL && hops < 16; hops++) {
		const LfSceneObjectAction *action = lf_scene_object_get_action(object);

		if (action == NULL || action->next_load_id == 0)
			return FALSE;
		object = lf_scene_find_object(scene, action->next_load_id);
		if (object != NULL && lf_scene_object_get_kind(object) == LF_SCENE_OBJECT_KIND_DOOR &&
		    !lf_action_system_is_open(actions, object) && lf_action_system_get_door_lock(actions, object) > 0)
			return TRUE;
	}
	return FALSE;
}

/* the nearest action object (not a door) within reach of a walk whose
 * chain opens a locked door, not tried yet */
static void
sense_unlocker(
	LfBrain      *self,
	LfSession    *session,
	LfBrainFacts *facts
){
	LfWorld *world = lf_session_get_world(session);
	LfActionSystem *actions = lf_session_get_action_system(session);
	LfBrainMemory *memory = lf_brain_get_memory(self);
	g_autoptr(GArray) refs = NULL;
	gfloat best_d = -1.0f;
	gfloat feet[3];
	guint i;

	if (!memory->seek_unlock || world == NULL || actions == NULL || facts->space == LF_SPACE_EXTERIOR)
		return;
	lf_session_get_player_position(session, feet);
	refs = lf_script_world_collect_objects(world, -1);
	for (i = 0; i < refs->len; i++) {
		LfScriptObjectRef *ref = &g_array_index(refs, LfScriptObjectRef, i);
		g_autofree gchar *key = NULL;
		gfloat center[3];
		gfloat d;

		if (lf_scene_object_get_kind(ref->object) == LF_SCENE_OBJECT_KIND_DOOR ||
		    lf_scene_object_get_action(ref->object) == NULL)
			continue;
		key = g_strdup_printf("unlock:%" G_GUINT64_FORMAT, (guint64)lf_scene_object_get_load_id(ref->object));
		if (g_hash_table_contains(memory->asked, key))
			continue;
		lf_script_object_center(ref, center);
		d = sqrtf((center[0] - feet[0]) * (center[0] - feet[0]) + (center[2] - feet[2]) * (center[2] - feet[2]));
		if (d > 24.0f || fabsf(center[1] - feet[1]) > 6.0f)
			continue;
		if (!opens_locked_door(lf_world_get_scene(world), actions, ref->object))
			continue;
		if (best_d < 0.0f || d < best_d) {
			best_d = d;
			facts->unlocker = (gint64)lf_scene_object_get_load_id(ref->object);
		}
	}
}

/*
 * sense_global_setter:
 * M24: in a dungeon, an action object whose action sets a global
 * variable that is not set and that a running quest's GLOBAL_VAR task
 * mirrors (Lysandus' coffin, global 43, which S0000022 waits on after
 * Medora's powder), not tried in vain before.  Into facts->global_setter.
 */
static void
sense_global_setter(
	LfBrain      *self,
	LfSession    *session,
	LfBrainFacts *facts
){
	LfWorld *world = lf_session_get_world(session);
	LfQuestMachine *machine = lf_session_get_quest_machine(session);
	LfBrainMemory *memory = lf_brain_get_memory(self);
	g_autoptr(GArray) refs = NULL;
	guint i;

	if (world == NULL || machine == NULL || facts->space != LF_SPACE_DUNGEON)
		return;
	refs = lf_script_world_collect_objects(world, -1);
	for (i = 0; i < refs->len && facts->global_setter == 0; i++) {
		LfScriptObjectRef *ref = &g_array_index(refs, LfScriptObjectRef, i);
		const LfSceneObjectAction *act = lf_scene_object_get_action(ref->object);
		g_autofree gchar *key = NULL;
		guint q;

		if (act == NULL || act->kind != LF_ACTION_KIND_SET_GLOBAL_VAR || act->magnitude < 0 ||
		    act->magnitude >= LF_QUEST_GLOBAL_VAR_COUNT || lf_quest_machine_get_global(machine, act->magnitude))
			continue;
		key = g_strdup_printf("use:%" G_GUINT64_FORMAT, (guint64)lf_scene_object_get_load_id(ref->object));
		if (g_hash_table_contains(memory->asked, key))
			continue;
		/* a running quest waits on it */
		for (q = 0; q < facts->n_quests; q++) {
			LfQuest *quest = lf_quest_machine_get_quest(machine, facts->quests[q].uid);
			guint t;

			if (quest == NULL)
				continue;
			for (t = 0; t < lf_quest_get_task_count(quest); t++) {
				const LfQuestTask *task = lf_quest_get_task(quest, t);

				if (task != NULL && task->kind == LF_QUEST_TASK_GLOBAL_VAR && task->global_var == act->magnitude) {
					facts->global_setter = (gint64)lf_scene_object_get_load_id(ref->object);
					break;
				}
			}
			if (facts->global_setter != 0)
				break;
		}
	}
}

/* =========================================================================
 * The facts
 * ========================================================================= */

void
lf_brain_sense(
	LfBrain      *self,
	LfBrainFacts *facts
){
	const LfBrainGoal *goal;
	LfBrainMemory *memory;
	LfSession *session;
	LfWorld *world;
	LfLocation *location;
	LfWorldTime *clock;
	LfPlayer *player;
	LfQuestMachine *machine;
	gboolean god_mode;
	guint64 uid;
	guint i;

	lf_brain_facts_clear(facts);
	session = lf_brain_get_session(self);
	goal = lf_brain_get_goal_parsed(self);
	memory = lf_brain_get_memory(self);
	facts->location = g_strdup("");
	facts->region = g_strdup("");
	facts->name = g_strdup("");
	facts->class_name = g_strdup("");
	facts->message = g_strdup(lf_brain_get_last_message(self) != NULL ? lf_brain_get_last_message(self) : "");
	facts->ending = g_strdup(lf_brain_get_ending(self) != NULL ? lf_brain_get_ending(self) : "");
	facts->game_completed = lf_brain_get_ending(self) != NULL;
	facts->nearest_loot = -1.0f;
	facts->train_skill = -1;
	if (session == NULL)
		return;
	facts->clock = lf_session_get_time(session);
	world = lf_session_get_world(session);
	player = lf_session_get_player(session);

	/* --- before the game: a character to create --- */
	if (world == NULL || lf_world_get_space(world) == LF_SPACE_NONE || player == NULL) {
		facts->chargen = lf_session_get_player_name(session) == NULL;
		return;
	}
	facts->have_world = TRUE;

	/* --- the place and the hour --- */
	facts->space = lf_world_get_space(world);
	location = lf_world_get_location(world);
	if (location != NULL) {
		g_free(facts->location);
		g_free(facts->region);
		facts->location = g_strdup(lf_location_get_name(location));
		facts->region = g_strdup(lf_location_get_region_name(location));
	}
	if (!lf_world_get_map_pixel(world, &facts->map_x, &facts->map_y)) {
		facts->map_x = -1;
		facts->map_y = -1;
	}
	clock = lf_session_get_world_time(session);
	if (clock != NULL) {
		facts->hour = lf_world_time_get_hour(clock);
		facts->game_seconds = (gint64)lf_world_time_to_seconds(clock);
		facts->day = (gint)(facts->game_seconds / 86400);
	}
	/* DFU IsNight is after 17:00 (the undead walk then): the brain is in by 17:00 */
	facts->night = facts->hour >= 17 || facts->hour < 6;

	/* --- the character --- */
	g_free(facts->name);
	g_free(facts->class_name);
	facts->name = g_strdup(lf_session_get_player_name(session) != NULL ? lf_session_get_player_name(session) : "");
	facts->class_name = g_strdup(lf_session_get_player_class(session) != NULL ? lf_session_get_player_class(session) : "");
	facts->level = lf_entity_get_level(LF_ENTITY(player));
	facts->gold = lf_entity_get_gold(LF_ENTITY(player));
	facts->dead = lf_entity_is_dead(LF_ENTITY(player));
	facts->paralyzed = lf_entity_get_effects(LF_ENTITY(player)) != NULL &&
	                   (lf_effect_manager_get_flags(lf_entity_get_effects(LF_ENTITY(player))) &
	                    LF_ENTITY_EFFECT_FLAGS_PARALYZED) != 0;
	facts->silenced = lf_entity_get_effects(LF_ENTITY(player)) != NULL &&
	                  (lf_effect_manager_get_flags(lf_entity_get_effects(LF_ENTITY(player))) &
	                   LF_ENTITY_EFFECT_FLAGS_SILENCED) != 0;
	facts->health = lf_entity_get_max_health(LF_ENTITY(player)) > 0 ?
	                (gdouble)lf_entity_get_health(LF_ENTITY(player)) / lf_entity_get_max_health(LF_ENTITY(player)) : 1.0;
	facts->fatigue = lf_entity_get_max_fatigue(LF_ENTITY(player)) > 0 ?
	                 (gdouble)lf_entity_get_fatigue(LF_ENTITY(player)) / lf_entity_get_max_fatigue(LF_ENTITY(player)) : 1.0;
	facts->magicka = lf_entity_get_max_magicka(LF_ENTITY(player)) > 0 ?
	                 (gdouble)lf_entity_get_magicka(LF_ENTITY(player)) / lf_entity_get_max_magicka(LF_ENTITY(player)) : 1.0;
	god_mode = FALSE;
	g_object_get(lf_session_get_config(session), "debug-god-mode", &god_mode, NULL);
	facts->god_mode = god_mode;

	/* --- around, the screen, the log --- */
	sense_foes(session, memory, facts);
	sense_loot(session, facts);
	sense_spells(session, facts);
	{
		guint64 prompt_uid;
		guint prompt;
		const gchar *quest;
		const gchar *text;

		if (lf_brain_get_prompt(self, &prompt_uid, &prompt, &quest, &text)) {
			facts->prompt = TRUE;
			facts->prompt_uid = prompt_uid;
			facts->prompt_id = prompt;
			facts->prompt_quest = g_strdup(quest != NULL ? quest : "");
			facts->prompt_text = g_strdup(text != NULL ? text : "");
		}
	}
	facts->talk_open = lf_session_get_talk(session) != NULL &&
	                   lf_talk_manager_get_npc(lf_session_get_talk(session)) != NULL;
	sense_quests(self, session, facts);
	sense_unread(self, session, facts);
	sense_pack_weapon(session, lf_brain_get_memory(self), facts);
	sense_guild(self, session, goal, facts);
	sense_clean_town(session, facts);
	sense_coven(self, session, goal, facts);
	sense_question(session, facts);
	facts->surrender = lf_brain_get_surrender(self);
	facts->court = lf_brain_get_court(self);
	/* a crime on the record and a guard of the watch near (60 m): the
	 * pursuit (no guard about: the play goes on, the record stays) */
	facts->pursued = FALSE;
	if (lf_session_get_crime(session) != NULL &&
	    lf_crime_system_get_crime(lf_session_get_crime(session)) != LF_CRIME_NONE) {
		LfEntityManager *manager = lf_session_get_entities(session);
		gfloat at[3];
		gfloat here[3];
		guint e;

		lf_session_get_player_position(session, here);
		for (e = 0; manager != NULL && e < lf_entity_manager_get_count(manager) && !facts->pursued; e++) {
			LfEntity *entity = lf_entity_manager_get_entity(manager, e);

			if (entity == NULL || lf_entity_is_dead(entity) || lf_entity_get_team(entity) != LF_MOBILE_TEAM_CITY_WATCH)
				continue;
			lf_entity_get_position(entity, at);
			facts->pursued = distance_to(at, here) <= 60.0f;
		}
	}
	sense_unlocker(self, session, facts);
	sense_global_setter(self, session, facts);
	{
		LfBuildingKey inside;
		LfBuildingDirectory *buildings = lf_session_get_buildings(session);

		if (lf_world_get_interior(world, &inside, NULL) && buildings != NULL) {
			const LfBuildingInfo *info = lf_building_directory_lookup(buildings,
				lf_building_directory_make_key(inside.block_x, inside.block_y, inside.record));

			facts->in_tavern = info != NULL && info->building_type == LF_BUILDING_TYPE_TAVERN;
			/* a shop that buys weapons and armour both (shops.yaml's
			 * "buys": a general store takes no armour) */
			facts->in_store = info != NULL && (info->building_type == LF_BUILDING_TYPE_PAWN_SHOP ||
			                                   info->building_type == LF_BUILDING_TYPE_ARMORER ||
			                                   info->building_type == LF_BUILDING_TYPE_WEAPON_SMITH);
			facts->in_bank = info != NULL && info->building_type == LF_BUILDING_TYPE_BANK;
			facts->in_temple = info != NULL && info->building_type == LF_BUILDING_TYPE_TEMPLE;
			facts->in_shop = info != NULL && (info->building_type == LF_BUILDING_TYPE_WEAPON_SMITH ||
			                                  info->building_type == LF_BUILDING_TYPE_GENERAL_STORE ||
			                                  info->building_type == LF_BUILDING_TYPE_PAWN_SHOP);
			facts->in_mages_hall = info != NULL && info->building_type == LF_BUILDING_TYPE_GUILD_HALL &&
			                       info->faction_id == lf_faction_table_find(lf_session_get_factions(session),
			                                                                 "The Mages Guild");
		}
	}
	facts->in_town = facts->space == LF_SPACE_EXTERIOR && location != NULL &&
	                 lf_session_get_buildings(session) != NULL &&
	                 lf_building_directory_get_count(lf_session_get_buildings(session)) > 0;
	/* a town with a tavern to spend the night in (a dungeon's few
	 * houses have none: the waits there go on where the player stands) */
	facts->has_tavern = FALSE;
	if (facts->in_town) {
		g_autoptr(GPtrArray) taverns = lf_building_directory_find_by_type(lf_session_get_buildings(session),
		                                                                  LF_BUILDING_TYPE_TAVERN);

		facts->has_tavern = taverns->len > 0;
	}
	/* a weapon smith or a store in this town */
	facts->has_weapon_shop = FALSE;
	if (facts->in_town) {
		g_autoptr(GPtrArray) smiths = lf_building_directory_find_by_type(lf_session_get_buildings(session),
		                                                                 LF_BUILDING_TYPE_WEAPON_SMITH);
		g_autoptr(GPtrArray) stores = lf_building_directory_find_by_type(lf_session_get_buildings(session),
		                                                                 LF_BUILDING_TYPE_GENERAL_STORE);

		facts->has_weapon_shop = smiths->len > 0 || stores->len > 0;
	}
	/* the material of the weapon the swings use */
	{
		LfMelee *melee = lf_session_get_melee(session);
		LfItem *weapon = melee != NULL ? lf_melee_get_weapon(melee) : NULL;
		LfEquipTable *table = lf_entity_get_equipment(LF_ENTITY(player));

		if (weapon == NULL && table != NULL)
			weapon = lf_equip_table_get_item(table, LF_EQUIP_SLOT_RIGHT_HAND);
		facts->weapon_material = weapon != NULL ? MAX(lf_item_get_material(weapon), 0) : -1;
		/* a quest's foe the weapon will not hurt: its material is
		 * needed before the trip (weapon_stages() buys it) */
		if (facts->weapon_material >= 0 && facts->quest_foe_metal > facts->weapon_material) {
			facts->need_metal = MAX(facts->need_metal, facts->quest_foe_metal);
			sense_shop_town(session, lf_brain_get_memory(self), facts);
		}
	}
	/* a temple in this town (it cures diseases) */
	facts->has_temple = FALSE;
	if (facts->in_town) {
		g_autoptr(GPtrArray) temples = lf_building_directory_find_by_type(lf_session_get_buildings(session),
		                                                                  LF_BUILDING_TYPE_TEMPLE);

		facts->has_temple = temples->len > 0;
	}
	/* the diseases carried (a lycanthrope's infection is one) */
	facts->diseases = lf_entity_get_effects(LF_ENTITY(player)) != NULL ?
	                  (gint)lf_effect_manager_count_bundles(lf_entity_get_effects(LF_ENTITY(player)),
	                                                        LF_BUNDLE_TYPE_DISEASE) : 0;
	/* the poisons working (a save taken under them may load a death) */
	facts->poisons = lf_entity_get_effects(LF_ENTITY(player)) != NULL ?
	                 (gint)lf_effect_manager_count_bundles(lf_entity_get_effects(LF_ENTITY(player)),
	                                                       LF_BUNDLE_TYPE_POISON) : 0;
	/* (and every live "Poison-" effect, whatever bundle brought it: a
	 * save of a level 11 run held Drothweed and Thyrwort that no poison
	 * bundle counted) */
	{
		LfEffectManager *manager = lf_entity_get_effects(LF_ENTITY(player));
		gint keyed = 0;
		guint b;
		guint e;

		for (b = 0; manager != NULL && b < lf_effect_manager_get_bundle_count(manager); b++) {
			LfLiveBundle *bundle = lf_effect_manager_get_bundle(manager, b);

			for (e = 0; e < lf_live_bundle_get_effect_count(bundle); e++)
				if (g_str_has_prefix(lf_effect_get_key(lf_live_bundle_get_effect(bundle, e)), "Poison-"))
					keyed++;
		}
		facts->poisons = MAX(facts->poisons, keyed);
	}
	/* a Mages Guild in this town (it sells spells to anyone) */
	/* (inside one of the town's buildings or its castle too: S0000004 is
	 * given in Castle Wayrest by night, and the run left for Scourg
	 * Barrow, then Daggerfall's hall, and the chapter's clock ran out) */
	facts->has_mages_hall = FALSE;
	if (location != NULL && lf_session_get_buildings(session) != NULL &&
	    lf_building_directory_get_count(lf_session_get_buildings(session)) > 0) {
		g_autoptr(GPtrArray) halls = lf_building_directory_find_by_faction(lf_session_get_buildings(session),
			lf_faction_table_find(lf_session_get_factions(session), "The Mages Guild"));

		facts->has_mages_hall = halls != NULL && halls->len > 0;
	}
	/* the spell that crosses the Mantellan Crux: in the book, else its price */
	facts->has_levitate = FALSE;
	facts->levitate_price = 0;
	{
		LfSpellbook *book = lf_entity_get_spellbook(LF_ENTITY(player));
		guint s;

		for (s = 0; book != NULL && s < lf_spellbook_get_count(book) && !facts->has_levitate; s++) {
			LfEffectBundleSettings *spell = lf_spellbook_get_spell(book, s);
			guint e;

			for (e = 0; spell != NULL && spell->effects != NULL && e < spell->effects->len; e++) {
				const LfEffectEntry *entry = g_ptr_array_index(spell->effects, e);

				if (entry != NULL && g_strcmp0(entry->key, "Levitate") == 0) {
					facts->has_levitate = TRUE;
					/* the agent may fly where no walk, fall or mechanism
					 * reaches (the Crux): it casts this spell itself */
					if (lf_agent_get_for_session(session) != NULL)
						lf_agent_set_flight(lf_agent_get_for_session(session), TRUE, spell->name);
				}
			}
		}
		/* the price looked up only while a chapter that needs it runs
		 * (lf_brain_needs_levitate()) */
		if (!facts->has_levitate && lf_brain_needs_levitate(facts)) {
			g_autoptr(LfEffectBundleSettings) spell = NULL;

			spell = lf_brain_standard_spell(session, "Levitate", &facts->levitate_price);
		}
	}

	/* the way out of a room with no walk back (Medora's chamber of
	 * Direnni Tower): Recall, its anchor and its pending choice */
	facts->has_recall = FALSE;
	facts->recall_price = 0;
	facts->recall_cost = 0;
	facts->max_magicka_points = lf_entity_get_max_magicka(LF_ENTITY(player));
	{
		LfSpellbook *book = lf_entity_get_spellbook(LF_ENTITY(player));
		LfEffectManager *effects = lf_entity_get_effects(LF_ENTITY(player));
		LfMagic *magic = lf_session_get_magic(session);
		LfEffectRegistry *registry = magic != NULL ? lf_magic_get_registry(magic) : NULL;
		guint s;

		for (s = 0; book != NULL && s < lf_spellbook_get_count(book) && !facts->has_recall; s++) {
			LfEffectBundleSettings *spell = lf_spellbook_get_spell(book, s);
			const LfEffectEntry *entry;

			if (spell == NULL || spell->effects == NULL || spell->effects->len != 1)
				continue;
			entry = g_ptr_array_index(spell->effects, 0);
			if (entry == NULL || g_strcmp0(entry->key, "Teleport-Effect") != 0)
				continue;
			facts->has_recall = TRUE;
			g_strlcpy(facts->recall_spell, spell->name != NULL ? spell->name : "", sizeof facts->recall_spell);
			if (registry != NULL)
				lf_magic_total_costs(registry, spell, LF_ENTITY(player), NULL, &facts->recall_cost);
		}
		/* (its price always: bought whenever the purse pays, as the
		 * way out of any dungeon's trap, lf-brain-decide.c) */
		if (!facts->has_recall) {
			g_autoptr(LfEffectBundleSettings) spell = NULL;

			spell = lf_brain_standard_spell(session, "Teleport-Effect", &facts->recall_price);
			if (spell != NULL && registry != NULL)
				lf_magic_total_costs(registry, spell, LF_ENTITY(player), NULL, &facts->recall_cost);
		}
		/* Cure Poison: a poison drains attributes while it works (Drothweed
		 * and Thyrwort left a level 11 run Strength 0, Personality 0: no
		 * weapon fitted in a pack its Strength carried nothing of) */
		facts->has_cure_poison = FALSE;
		facts->cure_poison_price = 0;
		facts->cure_poison_cost = 0;
		facts->cure_poison_spell[0] = '\0';
		for (s = 0; book != NULL && s < lf_spellbook_get_count(book) && !facts->has_cure_poison; s++) {
			LfEffectBundleSettings *spell = lf_spellbook_get_spell(book, s);
			const LfEffectEntry *entry;

			if (spell == NULL || spell->effects == NULL || spell->effects->len != 1)
				continue;
			entry = g_ptr_array_index(spell->effects, 0);
			if (entry == NULL || g_strcmp0(entry->key, "Cure-Poison") != 0)
				continue;
			facts->has_cure_poison = TRUE;
			g_strlcpy(facts->cure_poison_spell, spell->name != NULL ? spell->name : "", sizeof facts->cure_poison_spell);
			if (registry != NULL)
				lf_magic_total_costs(registry, spell, LF_ENTITY(player), NULL, &facts->cure_poison_cost);
		}
		if (!facts->has_cure_poison && facts->poisons > 0) {
			g_autoptr(LfEffectBundleSettings) spell = NULL;

			spell = lf_brain_standard_spell(session, "Cure-Poison", &facts->cure_poison_price);
			if (spell != NULL && registry != NULL)
				lf_magic_total_costs(registry, spell, LF_ENTITY(player), NULL, &facts->cure_poison_cost);
		}
		facts->anchored = effects != NULL && lf_effects_has_teleport_anchor(effects);
		if (effects != NULL && lf_effects_find_choice(effects) != NULL) {
			g_autofree gchar *label = lf_effects_get_choice_label(lf_effects_find_choice(effects), 1);

			facts->teleport_choice = g_strcmp0(label, "Teleport") == 0;
		}
		/* the walk back to the exit: for an anchor not yet set here, and
		 * after an exit walk that found no path (Recall at once, not
		 * after ten walks of a minute and more each in Medora's chamber) */
		{
			LfBrainMemory *memory = lf_brain_get_memory(self);

			facts->exit_checked = facts->has_recall && facts->space == LF_SPACE_DUNGEON &&
			                      (!facts->anchored || g_strcmp0(memory->anchor_location, facts->location) != 0 ||
			                       (memory->last_failed != NULL && memory->same_failures > 0 &&
			                        (strstr(memory->last_failed, "exit: no path") != NULL ||
			                         strstr(memory->last_failed, "exit: timed out") != NULL)));
			facts->exit_walkable = facts->exit_checked && lf_brain_exit_reachable(self);
		}
	}

	/* --- the region's bank: the loan owed (-1: none to be had) --- */
	facts->loan = -1;
	if (lf_session_get_economy(session) != NULL && lf_economy_get_bank(lf_session_get_economy(session)) != NULL &&
	    world != NULL && lf_world_get_location(world) != NULL) {
		LfBank *bank = lf_economy_get_bank(lf_session_get_economy(session));
		gint region = (gint)lf_location_get_region_index(lf_world_get_location(world));

		facts->loan = lf_bank_has_defaulted(bank, region) ? -1 : lf_bank_get_loan(bank, region, NULL);
	}

	/* --- the goal's run --- */
	uid = memory->goal_uid;
	if (uid == 0 && goal->kind == LF_BRAIN_GOAL_OPENING) {
		for (i = 0; i < facts->n_quests; i++)
			if (g_strcmp0(facts->quests[i].quest, "_BRISIEN") == 0)
				uid = facts->quests[i].uid;
	}
	/* the story's goals started over a save (the story scenarios start
	 * from the middle of the main quest): the Fighters Guild's run going
	 * (its quests are M...; the level work's guild, lf-brain-decide.c
	 * level_guild) is the level work's, as if the brain had taken it
	 * (without it the brain walked from the run to the hall and back for
	 * its work, every few seconds) */
	if (uid == 0 && (goal->kind == LF_BRAIN_GOAL_MAINQUEST || goal->kind == LF_BRAIN_GOAL_ENDING)) {
		for (i = 0; i < facts->n_quests && uid == 0; i++)
			if (facts->quests[i].quest != NULL && facts->quests[i].quest[0] == 'M')
				uid = facts->quests[i].uid;
		if (uid != 0) {
			memory->goal_uid = uid;
			g_message("brain: the run going is the level work's (%" G_GUINT64_FORMAT ")", uid);
		}
	}
	facts->goal_uid = uid;
	machine = lf_session_get_quest_machine(session);
	if (uid != 0) {
		gboolean success = FALSE;

		if (lf_brain_get_quest_end(self, uid, &success))
			facts->goal_status = success ? 2 : 3;
		else if (machine != NULL && lf_quest_machine_get_status(machine, uid) == LF_QUEST_STATUS_ACTIVE)
			facts->goal_status = 1;
		/* the opening ends when Brisienna was met: her quest goes quiet */
		if (goal->kind == LF_BRAIN_GOAL_OPENING && facts->goal_status == 1 && lf_brain_has_met(self, uid))
			facts->goal_status = 2;
	}
}

/* =========================================================================
 * The state the model reads
 * ========================================================================= */

static const gchar *
space_nick(LfSpace space)
{
	return lf_enum_to_nick(LF_TYPE_SPACE, (gint)space);
}

gchar *
lf_brain_facts_to_json(
	const LfBrainFacts *facts,
	const LfBrainGoal  *goal
){
	g_autoptr(JsonBuilder) builder = NULL;
	g_autoptr(JsonNode) root = NULL;
	guint i;

	builder = json_builder_new();
	json_builder_begin_object(builder);

	json_builder_set_member_name(builder, "goal");
	json_builder_add_string_value(builder, goal->text != NULL ? goal->text : "play");

	json_builder_set_member_name(builder, "player");
	json_builder_begin_object(builder);
	json_builder_set_member_name(builder, "name");
	json_builder_add_string_value(builder, facts->name != NULL ? facts->name : "");
	json_builder_set_member_name(builder, "class");
	json_builder_add_string_value(builder, facts->class_name != NULL ? facts->class_name : "");
	json_builder_set_member_name(builder, "level");
	json_builder_add_int_value(builder, facts->level);
	json_builder_set_member_name(builder, "gold");
	json_builder_add_int_value(builder, facts->gold);
	json_builder_set_member_name(builder, "health");
	json_builder_add_double_value(builder, floor(facts->health * 100.0 + 0.5) / 100.0);
	/* only when it holds: the facts of every other moment stay as they were */
	if (facts->paralyzed) {
		json_builder_set_member_name(builder, "paralyzed");
		json_builder_add_boolean_value(builder, TRUE);
	}
	json_builder_end_object(builder);

	json_builder_set_member_name(builder, "place");
	json_builder_begin_object(builder);
	json_builder_set_member_name(builder, "space");
	json_builder_add_string_value(builder, space_nick(facts->space));
	json_builder_set_member_name(builder, "location");
	json_builder_add_string_value(builder, facts->location != NULL ? facts->location : "");
	json_builder_set_member_name(builder, "region");
	json_builder_add_string_value(builder, facts->region != NULL ? facts->region : "");
	json_builder_set_member_name(builder, "hour");
	json_builder_add_int_value(builder, facts->hour);
	json_builder_end_object(builder);

	if (facts->n_foes > 0) {
		json_builder_set_member_name(builder, "foes");
		json_builder_begin_array(builder);
		for (i = 0; i < facts->n_foes; i++) {
			json_builder_begin_object(builder);
			json_builder_set_member_name(builder, "name");
			json_builder_add_string_value(builder, facts->foes[i].name);
			json_builder_set_member_name(builder, "level");
			json_builder_add_int_value(builder, facts->foes[i].level);
			json_builder_set_member_name(builder, "metres");
			json_builder_add_int_value(builder, (gint64)facts->foes[i].distance);
			if (facts->foes[i].immune) {
				json_builder_set_member_name(builder, "blades_do_not_hurt");
				json_builder_add_boolean_value(builder, TRUE);
			}
			json_builder_end_object(builder);
		}
		json_builder_end_array(builder);
	}

	json_builder_set_member_name(builder, "quests");
	json_builder_begin_array(builder);
	for (i = 0; i < facts->n_quests; i++) {
		const LfBrainQuest *quest = &facts->quests[i];

		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "title");
		json_builder_add_string_value(builder, quest->title);
		if (*quest->journal != '\0') {
			json_builder_set_member_name(builder, "journal");
			json_builder_add_string_value(builder, quest->journal);
		}
		if (quest->n_objs > 0) {
			guint j;

			json_builder_set_member_name(builder, "objectives");
			json_builder_begin_array(builder);
			for (j = 0; j < quest->n_objs; j++)
				json_builder_add_string_value(builder, quest->objs[j].text);
			json_builder_end_array(builder);
		}
		json_builder_end_object(builder);
	}
	json_builder_end_array(builder);

	if (facts->faction > 0) {
		json_builder_set_member_name(builder, "guild");
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "member");
		json_builder_add_boolean_value(builder, facts->member);
		json_builder_set_member_name(builder, "reputation");
		json_builder_add_int_value(builder, facts->reputation);
		json_builder_end_object(builder);
	}
	if (facts->question[0] != '\0') {
		json_builder_set_member_name(builder, "question");
		json_builder_add_string_value(builder, facts->question);
	}
	if (facts->message != NULL && *facts->message != '\0') {
		json_builder_set_member_name(builder, "last_message");
		json_builder_add_string_value(builder, facts->message);
	}
	json_builder_end_object(builder);
	root = json_builder_get_root(builder);
	return json_to_string(root, FALSE);
}
