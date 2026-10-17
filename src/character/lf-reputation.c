/*
 * lf-reputation.c - the reputation window's model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.5.  A row reads the faction table (name, reputation) and,
 * for a guild's own faction, the guild: the rank, the next rank's title,
 * the reputation and guild skill values it needs (Guild.RankReqRep,
 * RankReqSkillHigh, RankReqSkillLow, as lf_guild_calculate_rank()
 * compares them) and the services that open at it
 * (lf_guild_get_service_rank()).  See docs/ui/character-windows.org.
 */

#include "librefall.h"

#include <string.h>

LfReputationRow *
lf_reputation_row_copy(const LfReputationRow *row)
{
	LfReputationRow *copy;

	g_return_val_if_fail(row != NULL, NULL);

	copy = g_new(LfReputationRow, 1);
	*copy = *row;
	copy->name = g_strdup(row->name);
	copy->standing = g_strdup(row->standing);
	copy->rank_title = g_strdup(row->rank_title);
	copy->next_title = g_strdup(row->next_title);
	copy->next_text = g_strdup(row->next_text);
	return copy;
}

void
lf_reputation_row_free(LfReputationRow *row)
{
	if (row == NULL)
		return;
	g_free(row->name);
	g_free(row->standing);
	g_free(row->rank_title);
	g_free(row->next_title);
	g_free(row->next_text);
	g_free(row);
}

G_DEFINE_BOXED_TYPE(LfReputationRow, lf_reputation_row, lf_reputation_row_copy, lf_reputation_row_free)

const gchar *
lf_reputation_standing(gint reputation)
{
	if (reputation < -50)
		return "Hated";
	if (reputation <= -21)
		return "Hostile";
	if (reputation < 0)
		return "Disliked";
	if (reputation < 10)
		return "Neutral";
	if (reputation < 30)
		return "Liked";
	if (reputation < 60)
		return "Honored";
	return "Revered";
}

/* what a service is, in a few words (our own phrasing) */
static const gchar *
service_text(LfGuildService service)
{
	switch (service) {
	case LF_GUILD_SERVICE_TRAINING:          return "training";
	case LF_GUILD_SERVICE_QUESTS:            return "quests";
	case LF_GUILD_SERVICE_REPAIR:            return "repairs";
	case LF_GUILD_SERVICE_IDENTIFY:          return "identifying items";
	case LF_GUILD_SERVICE_DONATE:            return "donations";
	case LF_GUILD_SERVICE_CURE_DISEASE:      return "curing diseases";
	case LF_GUILD_SERVICE_BUY_POTIONS:       return "buying potions";
	case LF_GUILD_SERVICE_MAKE_POTIONS:      return "the potion maker";
	case LF_GUILD_SERVICE_BUY_SPELLS:
	case LF_GUILD_SERVICE_BUY_SPELLS_MAGES:  return "buying spells";
	case LF_GUILD_SERVICE_MAKE_SPELLS:       return "the spellmaker";
	case LF_GUILD_SERVICE_BUY_MAGIC_ITEMS:   return "buying magic items";
	case LF_GUILD_SERVICE_MAKE_MAGIC_ITEMS:  return "the item maker";
	case LF_GUILD_SERVICE_SELL_MAGIC_ITEMS:  return "selling magic items";
	case LF_GUILD_SERVICE_TELEPORT:          return "teleportation";
	case LF_GUILD_SERVICE_DAEDRA_SUMMONING:  return "summoning Daedra";
	case LF_GUILD_SERVICE_SPYMASTER:         return "the spymaster";
	case LF_GUILD_SERVICE_BUY_SOULGEMS:      return "buying soul gems";
	case LF_GUILD_SERVICE_RECEIVE_ARMOR:     return "a suit of armor";
	case LF_GUILD_SERVICE_RECEIVE_HOUSE:     return "a house";
	default:                                 return NULL;
	}
}

/* "Archery, Axe or Long Blade" */
static gchar *
skills_list(GArray *skills)
{
	GString *text;
	guint i;

	text = g_string_new(NULL);
	for (i = 0; i < skills->len; i++) {
		g_autofree gchar *name = lf_skill_get_display_name(g_array_index(skills, LfSkill, i));

		if (i > 0)
			g_string_append(text, i + 1 == skills->len ? " or " : ", ");
		g_string_append(text, name);
	}
	return g_string_free(text, FALSE);
}

/*
 * next_rank_text:
 * "Next: Journeyman (rank 3).  Needs reputation 30 (you have 12), one of
 * Archery or Axe at 40 and another at 30.  Brings the spellmaker."
 */
static gchar *
next_rank_text(
	LfReputationRow *row,
	LfGuild         *guild,
	LfEntity        *player
){
	g_autoptr(GArray) skills = NULL;
	GString *text;
	gboolean any;
	gint high;
	gint low;
	gint s;

	text = g_string_new(NULL);
	if (row->next_rank == 0)
		g_string_append_printf(text, "Join as %s.", row->next_title != NULL ? row->next_title : "a member");
	else if (row->next_title != NULL)
		g_string_append_printf(text, "Next: %s (rank %d).", row->next_title, row->next_rank);
	else
		g_string_append_printf(text, "Next: rank %d.", row->next_rank);
	g_string_append_printf(text, " Needs reputation %d (you have %d)", row->next_reputation, row->reputation);
	skills = lf_guild_get_guild_skills(guild);
	if (skills->len > 0 && lf_guild_get_skill_requirements(guild, row->next_rank, &high, &low)) {
		g_autofree gchar *names = skills_list(skills);

		g_string_append_printf(text, ", one of %s at %d and another at %d", names, high, low);
	}
	g_string_append_c(text, '.');
	/* the services that open at the next rank */
	any = FALSE;
	for (s = 0; s <= (gint)LF_GUILD_SERVICE_RECEIVE_HOUSE; s++) {
		const gchar *what;

		if (!lf_guild_offers_service(guild, (LfGuildService)s) ||
		    lf_guild_get_service_rank(guild, (LfGuildService)s) != row->next_rank)
			continue;
		what = service_text((LfGuildService)s);
		if (what == NULL || strstr(text->str, what) != NULL)
			continue;
		g_string_append(text, any ? ", " : " Brings ");
		g_string_append(text, what);
		any = TRUE;
	}
	if (any)
		g_string_append_c(text, '.');
	(void)player;
	return g_string_free(text, FALSE);
}

LfReputationRow *
lf_reputation_row_new(
	LfSession *session,
	gint       faction
){
	LfFactionTable *factions;
	LfGuildManager *guilds;
	LfReputationRow *row;
	LfPlayer *player;
	LfGuild *guild;
	const gchar *name;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	factions = lf_session_get_factions(session);
	if (factions == NULL || lf_faction_table_get_faction(factions, faction) == NULL)
		return NULL;
	guilds = lf_session_get_guilds(session);
	player = lf_session_get_player(session);
	name = lf_faction_table_get_name(factions, faction);

	row = g_new0(LfReputationRow, 1);
	row->faction = faction;
	row->name = g_strdup(name != NULL ? name : "");
	row->reputation = lf_faction_table_get_reputation(factions, faction);
	row->standing = g_strdup(lf_reputation_standing(row->reputation));
	row->bar = CLAMP(((gdouble)row->reputation + 100.0) / 200.0, 0.0, 1.0);
	row->rank = -1;
	row->next_rank = -1;
	row->guild_kind = guilds != NULL ? lf_guild_manager_get_guild_kind(guilds, faction) : LF_GUILD_KIND_NONE;
	guild = row->guild_kind != LF_GUILD_KIND_NONE ? lf_guild_manager_get_guild(guilds, faction) : NULL;
	/* only the guild's own faction is the guild's row (its trainers'
	 * and questers' subfactions are factions of their own) */
	row->guild = guild != NULL && lf_guild_get_faction_id(guild) == faction;
	if (!row->guild)
		return row;

	row->member = lf_guild_is_member(guild);
	row->rank = row->member ? lf_guild_get_rank(guild) : -1;
	row->rank_title = row->member ? g_strdup(lf_guild_get_rank_title(guild, -1)) : NULL;
	/* the next rank: joining for outsiders, else one up while titles last */
	if (!row->member)
		row->next_rank = 0;
	else if (row->rank + 1 < LF_GUILD_RANK_COUNT && lf_guild_get_skill_requirements(guild, row->rank + 1, NULL, NULL))
		row->next_rank = row->rank + 1;
	if (row->next_rank >= 0) {
		LfEntity *entity = player != NULL ? LF_ENTITY(player) : NULL;

		row->next_title = g_strdup(lf_guild_get_rank_title(guild, row->next_rank));
		row->next_reputation = lf_guild_get_required_reputation(guild, row->next_rank);
		if (entity != NULL)
			row->next_ready = row->next_rank == 0 ?
				lf_guild_is_eligible(guild, entity, row->reputation) :
				lf_guild_calculate_rank(guild, entity, row->reputation) >= row->next_rank;
		row->next_text = next_rank_text(row, guild, entity);
	} else {
		row->next_text = g_strdup("The highest rank.");
	}
	return row;
}

/* guilds first (members first), then factions; each part by name */
static gint
compare_rows(
	gconstpointer a,
	gconstpointer b
){
	const LfReputationRow *x = *(const LfReputationRow * const *)a;
	const LfReputationRow *y = *(const LfReputationRow * const *)b;

	if (x->guild != y->guild)
		return x->guild ? -1 : 1;
	if (x->member != y->member)
		return x->member ? -1 : 1;
	return g_ascii_strcasecmp(x->name, y->name);
}

GPtrArray *
lf_reputation_collect(
	LfSession          *session,
	LfReputationFilter  filter
){
	g_autoptr(GArray) ids = NULL;
	LfFactionTable *factions;
	GPtrArray *rows;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	rows = g_ptr_array_new_with_free_func((GDestroyNotify)lf_reputation_row_free);
	factions = lf_session_get_factions(session);
	if (factions == NULL)
		return rows;
	ids = lf_faction_table_get_ids(factions);
	for (i = 0; i < ids->len; i++) {
		LfReputationRow *row;
		gboolean keep;

		row = lf_reputation_row_new(session, g_array_index(ids, gint, i));
		if (row == NULL)
			continue;
		switch (filter) {
		case LF_REPUTATION_FILTER_GUILDS:
			keep = row->guild;
			break;
		case LF_REPUTATION_FILTER_ALL:
			keep = TRUE;
			break;
		case LF_REPUTATION_FILTER_KNOWN:
		default:
			keep = row->member || row->reputation != 0;
			break;
		}
		if (keep)
			g_ptr_array_add(rows, row);
		else
			lf_reputation_row_free(row);
	}
	g_ptr_array_sort(rows, compare_rows);
	return rows;
}
