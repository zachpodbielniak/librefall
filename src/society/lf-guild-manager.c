/*
 * lf-guild-manager.c - the player's guild memberships and guild services
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.2 (m6-society).  Ports Daggerfall Unity's GuildManager (memberships,
 * GetGuildGroup, the initiation quests), Guild.UpdateRank, Services.cs
 * (GuildNpcServices), the service parts of
 * DaggerfallGuildServicePopupWindow (OnPush healing, DoGuildService
 * access), DaggerfallGuildServiceCureDisease, DaggerfallGuildServiceDonation,
 * DaggerfallQuestPopupWindow (Daedra summoning), DaggerfallTeleportPopUp
 * and KnightlyOrder.ReceiveArmor / ReceiveHouse; FormulaHelper's
 * CalculateCost, CalculateTradePrice and the summoning formulas (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop).
 *
 * Which guild a faction belongs to (resolve()): the NPC service table
 * first (GuildNpcServices ids), then the faction's guild group as
 * GuildManager.GetGuildGroup reads it (a god takes its first child's).
 * The guild's own faction is the table's id for the fighters, mages,
 * thieves and Dark Brotherhood when FACTION.TXT has it, else the top of
 * the faction's chain of the same guild group (synthetic data); a
 * temple's is its deity (the nearest god above, or the temple itself);
 * a knightly order's and a coven's their own.  One membership per kind
 * (DFU keys memberships by guild group).
 *
 * The faction politics (lf_faction_table_advance()) run from update()
 * with a random stream of their own, seeded from the session seed, so
 * they never shift the rolls of combat, loot or the AI.
 */

#include "librefall.h"
#include "society/lf-society-private.h"
#include "society/lf-guild-private.h"
#include "items/lf-items-private.h"

#include <string.h>

/* memberships are indexed by LfGuildKind */
#define KIND_COUNT (LF_GUILD_KIND_WITCHES_COVEN + 1)

/* the politics stream's seed salt */
#define POLITICS_SALT (G_GUINT64_CONSTANT(0x50C1E7A1F4C710B5))

struct _LfGuildManager {
	GObject         parent_instance;

	LfFactionTable *factions;   /* owned */
	LfHookBus      *hooks;      /* owned, nullable */
	guint           quest_hook; /* quest-ended handler, 0 none */

	GHashTable     *guilds;     /* gint guild faction -> LfGuild (owned) */
	gint            membership[KIND_COUNT];   /* guild faction id, 0 none */

	gboolean        names_tried;
	gchar         **titles[KIND_COUNT];        /* per kind, NULL without */

	LfRandom       *politics;   /* owned, lazily seeded */
	GPtrArray      *pending;    /* gchar*: initiation quests won */

	/* M7: PlayerEntity's crime guild requirements, [0] the Thieves
	 * Guild (thefts), [1] the Dark Brotherhood (murders) */
	gint            crime_tally[2];
	guint32         letter_time[2];  /* classic minute of the letter, 0 none */
	gint            summon_index;
	gint            summon_day;

	/* M23 (U23.5): optional singers' rank. -1 is not a member. Not a
	 * guild kind: an unknown faction id still does not round-trip. */
	gint            bards_rank;
};

G_DEFINE_FINAL_TYPE(LfGuildManager, lf_guild_manager, G_TYPE_OBJECT)

/* --- lifecycle --- */

static void
lf_guild_manager_dispose(GObject *object)
{
	LfGuildManager *self;

	self = LF_GUILD_MANAGER(object);
	if (self->hooks != NULL && self->quest_hook != 0)
		lf_hook_bus_disconnect(self->hooks, self->quest_hook);
	self->quest_hook = 0;
	g_clear_object(&self->factions);
	g_clear_object(&self->hooks);
	g_clear_object(&self->politics);
	if (self->guilds != NULL)
		g_hash_table_remove_all(self->guilds);
	G_OBJECT_CLASS(lf_guild_manager_parent_class)->dispose(object);
}

static void
lf_guild_manager_finalize(GObject *object)
{
	LfGuildManager *self;
	guint i;

	self = LF_GUILD_MANAGER(object);
	g_hash_table_unref(self->guilds);
	g_ptr_array_unref(self->pending);
	for (i = 0; i < KIND_COUNT; i++)
		g_strfreev(self->titles[i]);
	G_OBJECT_CLASS(lf_guild_manager_parent_class)->finalize(object);
}

static void
lf_guild_manager_class_init(LfGuildManagerClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_guild_manager_dispose;
	object_class->finalize = lf_guild_manager_finalize;
}

static void
lf_guild_manager_init(LfGuildManager *self)
{
	self->guilds = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_object_unref);
	self->pending = g_ptr_array_new_with_free_func(g_free);
	/* zero-init would look like rank 0, which is a member */
	self->bards_rank = -1;
}

/*
 * on_quest_ended:
 * GuildManager.QuestMachine_OnQuestEnded: winning the Thieves Guild's or
 * the Dark Brotherhood's initiation quest makes the player a member.
 * The join waits for the next update(), which knows the clock.
 */
static gboolean
on_quest_ended(
	LfHookEvent *event,
	gpointer     user_data
){
	LfGuildManager *self;
	const gchar *quest;
	g_autoptr(GVariant) a = NULL;
	g_autoptr(GVariant) b = NULL;

	self = LF_GUILD_MANAGER(user_data);
	quest = lf_hook_event_get_string(event, "quest");
	if (quest == NULL || !lf_hook_event_get_boolean(event, "success", FALSE))
		return FALSE;
	a = lf_society_table_node(NULL, "guilds", "initiation-quests/thieves-guild");
	b = lf_society_table_node(NULL, "guilds", "initiation-quests/dark-brotherhood");
	if ((a != NULL && g_variant_is_of_type(a, G_VARIANT_TYPE_STRING) &&
	     g_ascii_strcasecmp(g_variant_get_string(a, NULL), quest) == 0) ||
	    (b != NULL && g_variant_is_of_type(b, G_VARIANT_TYPE_STRING) &&
	     g_ascii_strcasecmp(g_variant_get_string(b, NULL), quest) == 0))
		g_ptr_array_add(self->pending, g_strdup(quest));
	return FALSE;
}

LfGuildManager *
lf_guild_manager_new(
	LfFactionTable *factions,
	LfHookBus      *hooks
){
	LfGuildManager *self;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(factions), NULL);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfGuildManager *)g_object_new(LF_TYPE_GUILD_MANAGER, NULL);
	self->factions = (LfFactionTable *)g_object_ref(factions);
	if (hooks != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(hooks);
		self->quest_hook = lf_hook_bus_connect(hooks, LF_HOOK_QUEST_ENDED, on_quest_ended,
		                                       self, NULL, LF_HOOK_PRIORITY_DEFAULT);
	}
	return self;
}

/* --- which guild a faction belongs to --- */

/* a guilds.yaml faction id when FACTION.TXT has it, else 0 */
static gint
table_faction(
	LfGuildManager *self,
	const gchar    *key
){
	g_autofree gchar *path = NULL;
	gint id;

	path = g_strdup_printf("faction-ids/%s", key);
	id = lf_society_table_int(NULL, "guilds", path, 0);
	if (id <= 0 || lf_faction_table_get_faction(self->factions, id) == NULL)
		return 0;
	return id;
}

/* @id lies at or under @ancestor in the tree */
static gboolean
descends_from(
	LfGuildManager *self,
	gint            id,
	gint            ancestor
){
	guint hops;

	for (hops = 0; id != 0 && hops < 64; hops++) {
		if (id == ancestor)
			return TRUE;
		id = lf_faction_table_get_parent(self->factions, id);
	}
	return FALSE;
}

/* the top of @id's chain of factions sharing its guild group */
static gint
group_root(
	LfGuildManager *self,
	gint            id
){
	const LfFactionData *data;
	guint hops;

	data = lf_faction_table_get_faction(self->factions, id);
	for (hops = 0; data != NULL && hops < 64; hops++) {
		const LfFactionData *parent;

		parent = lf_faction_table_get_faction(self->factions, data->parent);
		if (parent == NULL || parent->ggroup != data->ggroup)
			break;
		data = parent;
	}
	return data != NULL ? data->id : id;
}

/* the nearest god at or above @id, 0 for none */
static gint
god_above(
	LfGuildManager *self,
	gint            id
){
	guint hops;

	for (hops = 0; id != 0 && hops < 64; hops++) {
		const LfFactionData *data;

		data = lf_faction_table_get_faction(self->factions, id);
		if (data == NULL)
			return 0;
		if (data->type == (gint)LF_FACTION_TYPE_GOD)
			return id;
		id = data->parent;
	}
	return 0;
}

/* @id is listed in the integer table @path */
static gboolean
table_lists(
	const gchar *path,
	gint         id
){
	g_autoptr(GArray) ids = NULL;
	guint i;

	ids = lf_society_table_ints(NULL, "guilds", path);
	for (i = 0; i < ids->len; i++) {
		if (g_array_index(ids, gint, i) == id)
			return TRUE;
	}
	return FALSE;
}

/*
 * resolve:
 * The kind of guild @faction_id belongs to and the guild's own faction
 * (0 when the kind is known but not the guild: a generic temple
 * missionary, a knightly order's smith).
 */
static LfGuildKind
resolve(
	LfGuildManager *self,
	gint            faction_id,
	gint           *out_guild
){
	g_autofree gchar *service_path = NULL;
	g_autoptr(GVariant) service = NULL;
	const LfFactionData *data;
	gint group;
	gint id;

	*out_guild = 0;
	if (faction_id <= 0)
		return LF_GUILD_KIND_NONE;

	/* 1. the GuildNpcServices factions */
	service_path = g_strdup_printf("npc-services/%d", faction_id);
	service = lf_society_table_node(NULL, "guilds", service_path);
	if (service != NULL) {
		const gchar *kind_nick;
		gint kind;

		kind_nick = lf_society_variant_string(service, "kind");
		if (kind_nick == NULL || !lf_enum_from_nick(LF_TYPE_GUILD_KIND, kind_nick, &kind))
			return LF_GUILD_KIND_NONE;
		switch ((LfGuildKind)kind) {
		case LF_GUILD_KIND_FIGHTERS_GUILD:
			*out_guild = table_faction(self, "fighters-guild");
			break;
		case LF_GUILD_KIND_MAGES_GUILD:
			*out_guild = table_faction(self, "mages-guild");
			break;
		case LF_GUILD_KIND_THIEVES_GUILD:
			*out_guild = table_faction(self, "thieves-guild");
			break;
		case LF_GUILD_KIND_DARK_BROTHERHOOD:
			*out_guild = table_faction(self, "dark-brotherhood");
			break;
		case LF_GUILD_KIND_TEMPLE:
			id = lf_society_variant_int(service, "deity", 0);
			*out_guild = id > 0 && lf_faction_table_get_faction(self->factions, id) != NULL
			             ? id : 0;
			break;
		default:
			break;
		}
		return (LfGuildKind)kind;
	}

	/* 2. GetGuildGroup: shops marked as halls are not; a god takes its
	 * first child's group */
	if (table_lists("not-guilds", faction_id))
		return LF_GUILD_KIND_NONE;
	data = lf_faction_table_get_faction(self->factions, faction_id);
	if (data == NULL)
		return LF_GUILD_KIND_NONE;
	group = data->ggroup;
	if (data->type == (gint)LF_FACTION_TYPE_GOD && group == (gint)LF_GUILD_GROUP_NONE) {
		g_autoptr(GArray) children = NULL;

		children = lf_faction_table_get_children(self->factions, faction_id);
		if (children->len > 0)
			group = (gint)lf_faction_table_get_guild_group(self->factions,
			                                               g_array_index(children, gint, 0));
	}

	switch (group) {
	case LF_GUILD_GROUP_FIGHTERS_GUILD:
		id = table_faction(self, "fighters-guild");
		*out_guild = id != 0 ? id : group_root(self, faction_id);
		return LF_GUILD_KIND_FIGHTERS_GUILD;
	case LF_GUILD_GROUP_MAGES_GUILD:
		id = table_faction(self, "mages-guild");
		*out_guild = id != 0 ? id : group_root(self, faction_id);
		return LF_GUILD_KIND_MAGES_GUILD;
	case LF_GUILD_GROUP_DARK_BROTHERHOOD:
		id = table_faction(self, "dark-brotherhood");
		*out_guild = id != 0 ? id : group_root(self, faction_id);
		return LF_GUILD_KIND_DARK_BROTHERHOOD;
	case LF_GUILD_GROUP_GENERAL_POPULACE:
		/* the general populace is the Thieves Guild only for the guild
		 * itself, its members and the thieves */
		id = table_faction(self, "thieves-guild");
		if (id != 0 && descends_from(self, faction_id, id)) {
			*out_guild = id;
			return LF_GUILD_KIND_THIEVES_GUILD;
		}
		if (data->type == (gint)LF_FACTION_TYPE_THIEVES) {
			*out_guild = id != 0 ? id : group_root(self, faction_id);
			return LF_GUILD_KIND_THIEVES_GUILD;
		}
		return LF_GUILD_KIND_NONE;
	case LF_GUILD_GROUP_HOLY_ORDER:
		if (faction_id == table_faction(self, "generic-temple") ||
		    faction_id == table_faction(self, "generic-knightly-order"))
			return LF_GUILD_KIND_NONE;
		id = god_above(self, faction_id);
		if (id == 0 && data->type == (gint)LF_FACTION_TYPE_TEMPLE)
			id = faction_id;
		if (id == 0)
			return LF_GUILD_KIND_NONE;
		*out_guild = id;
		return LF_GUILD_KIND_TEMPLE;
	case LF_GUILD_GROUP_KNIGHTLY_ORDER:
		if (table_lists("knightly-orders", faction_id) ||
		    data->type == (gint)LF_FACTION_TYPE_GROUP) {
			*out_guild = faction_id;
			return LF_GUILD_KIND_KNIGHTLY_ORDER;
		}
		return LF_GUILD_KIND_NONE;
	case LF_GUILD_GROUP_WITCHES:
		*out_guild = faction_id;
		return LF_GUILD_KIND_WITCHES_COVEN;
	default:
		break;
	}
	if (data->type == (gint)LF_FACTION_TYPE_WITCHES_COVEN) {
		*out_guild = faction_id;
		return LF_GUILD_KIND_WITCHES_COVEN;
	}
	return LF_GUILD_KIND_NONE;
}

/* the guild object of a guild faction, created on first use */
static LfGuild *
ensure_guild(
	LfGuildManager *self,
	LfGuildKind     kind,
	gint            guild_faction
){
	LfGuild *guild;
	const LfFactionData *data;

	guild = (LfGuild *)g_hash_table_lookup(self->guilds, GINT_TO_POINTER(guild_faction));
	if (guild != NULL)
		return guild;
	guild = lf_guild_new(kind, guild_faction);
	if (self->titles[kind] != NULL)
		lf_guild_set_titles(guild, (const gchar * const *)self->titles[kind]);
	data = lf_faction_table_get_faction(self->factions, guild_faction);
	if (data != NULL)
		lf_guild_set_region(guild, data->region);
	g_hash_table_insert(self->guilds, GINT_TO_POINTER(guild_faction), guild);
	return guild;
}

LfGuild *
lf_guild_manager_get_guild(
	LfGuildManager *self,
	gint            faction_id
){
	LfGuildKind kind;
	gint guild_faction;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), NULL);

	kind = resolve(self, faction_id, &guild_faction);
	if (kind == LF_GUILD_KIND_NONE || guild_faction == 0)
		return NULL;
	return ensure_guild(self, kind, guild_faction);
}

LfGuildKind
lf_guild_manager_get_guild_kind(
	LfGuildManager *self,
	gint            faction_id
){
	gint guild_faction;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), LF_GUILD_KIND_NONE);

	return resolve(self, faction_id, &guild_faction);
}

gint
lf_guild_manager_get_hall_faction(
	LfGuildManager *self,
	gint            npc_faction_id,
	gint            building_faction_id
){
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), npc_faction_id);

	if (building_faction_id > 0 && lf_guild_manager_get_guild(self, building_faction_id) != NULL)
		return building_faction_id;
	return npc_faction_id;
}

LfGuild *
lf_guild_manager_get_membership(
	LfGuildManager *self,
	LfGuildKind     kind
){
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), NULL);

	if ((guint)kind >= KIND_COUNT || self->membership[kind] == 0)
		return NULL;
	return (LfGuild *)g_hash_table_lookup(self->guilds,
	                                      GINT_TO_POINTER(self->membership[kind]));
}

GArray *
lf_guild_manager_get_memberships(LfGuildManager *self)
{
	GArray *ids;
	guint i;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), NULL);

	ids = g_array_new(FALSE, FALSE, sizeof(gint));
	for (i = 0; i < KIND_COUNT; i++) {
		if (self->membership[i] != 0)
			g_array_append_val(ids, self->membership[i]);
	}
	return ids;
}

gboolean
lf_guild_manager_is_member(
	LfGuildManager *self,
	gint            faction_id
){
	LfGuild *guild;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);

	guild = lf_guild_manager_get_guild(self, faction_id);
	return guild != NULL && lf_guild_is_member(guild);
}

gint
lf_guild_manager_get_rank(
	LfGuildManager *self,
	gint            faction_id
){
	LfGuild *guild;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), -1);

	guild = lf_guild_manager_get_guild(self, faction_id);
	return guild != NULL ? lf_guild_get_rank(guild) : -1;
}

const gchar *
lf_guild_manager_get_rank_title(
	LfGuildManager *self,
	gint            faction_id
){
	LfGuild *guild;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), NULL);

	guild = lf_guild_manager_get_guild(self, faction_id);
	if (guild == NULL || !lf_guild_is_member(guild))
		return NULL;
	return lf_guild_get_rank_title(guild, -1);
}

/* --- rank titles --- */

gboolean
lf_guild_manager_load_names(
	LfGuildManager *self,
	LfVfs          *vfs
){
	g_autoptr(LfSocietyNamePool) pool = NULL;
	GHashTableIter iter;
	gpointer value;
	gboolean found;
	guint kind;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);
	g_return_val_if_fail(vfs == NULL || LF_IS_VFS(vfs), FALSE);

	self->names_tried = TRUE;
	pool = lf_society_name_pool_new_for_vfs(vfs, NULL);
	if (pool == NULL)
		return FALSE;

	/* rank-titles/<kind>: ten ordinals per kind */
	found = FALSE;
	for (kind = 1; kind < KIND_COUNT; kind++) {
		g_autofree gchar *path = NULL;
		g_autoptr(GArray) ordinals = NULL;
		gchar **titles;
		guint r;

		path = g_strdup_printf("rank-titles/%s",
		                       lf_enum_to_nick(LF_TYPE_GUILD_KIND, (gint)kind));
		ordinals = lf_society_table_ints(NULL, "guilds", path);
		if (ordinals->len < LF_GUILD_RANK_COUNT)
			continue;
		titles = g_new0(gchar *, LF_GUILD_RANK_COUNT + 1);
		for (r = 0; r < LF_GUILD_RANK_COUNT; r++) {
			const gchar *title;

			title = lf_society_name_pool_get(pool, g_array_index(ordinals, gint, r));
			titles[r] = g_strdup(title != NULL ? title : "");
		}
		g_strfreev(self->titles[kind]);
		self->titles[kind] = titles;
		found = TRUE;
	}

	/* guilds made before the names arrived */
	g_hash_table_iter_init(&iter, self->guilds);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		LfGuild *guild;

		guild = LF_GUILD(value);
		lf_guild_set_titles(guild,
			(const gchar * const *)self->titles[lf_guild_get_kind(guild)]);
	}
	return found;
}

/* --- the macros of a guild's messages --- */

/*
 * guild_context:
 * The macros Guild / Temple / KnightlyOrder MacroDataSources answer:
 * %a (the training price), %lev and %pct (the player's title), %god and
 * %gdd (the temple's deity and its description), %fon and %kno (the
 * guild's name), %dng (a revealed dungeon).
 */
static LfMacroTable *
guild_context(
	LfGuildManager *self,
	LfSession      *session,
	LfGuild        *guild,
	const gchar    *dungeon
){
	g_autofree gchar *amount = NULL;
	g_autoptr(LfSocietyNamePool) pool = NULL;
	LfMacroTable *table;
	const gchar *name;
	const gchar *title;
	LfPlayer *player;
	gint ordinal;

	table = lf_macro_table_new(NULL);
	if (guild == NULL)
		return table;
	player = session != NULL ? lf_session_get_player(session) : NULL;
	amount = g_strdup_printf("%d",
		lf_guild_get_training_price(guild, player != NULL ?
		                            lf_entity_get_level(LF_ENTITY(player)) : 1));
	lf_macro_table_set(table, "%a", amount);
	title = lf_guild_get_rank_title(guild, -1);
	if (title != NULL && title[0] != '\0') {
		lf_macro_table_set(table, "%lev", title);
		lf_macro_table_set(table, "%pct", title);
	}
	name = lf_faction_table_get_name(self->factions, lf_guild_get_faction_id(guild));
	if (name != NULL) {
		lf_macro_table_set(table, "%fon", name);
		lf_macro_table_set(table, "%kno", name);
		if (lf_guild_get_kind(guild) == LF_GUILD_KIND_TEMPLE)
			lf_macro_table_set(table, "%god", name);
	}
	ordinal = lf_guild_get_deity_description(guild);
	if (ordinal >= 0 && session != NULL) {
		pool = lf_society_name_pool_new_for_vfs(lf_session_get_vfs(session), NULL);
		if (pool != NULL && lf_society_name_pool_get(pool, ordinal) != NULL)
			lf_macro_table_set(table, "%gdd", lf_society_name_pool_get(pool, ordinal));
	}
	if (dungeon != NULL)
		lf_macro_table_set(table, "%dng", dungeon);
	return table;
}

/* posts TEXT.RSC record @id (or @fallback) with the guild's macros */
static void
post_guild_text(
	LfGuildManager *self,
	LfSession      *session,
	LfGuild        *guild,
	guint           id,
	gboolean        random_variant,
	const gchar    *fallback,
	const gchar    *dungeon
){
	g_autoptr(LfMacroTable) context = NULL;
	g_auto(GStrv) lines = NULL;

	if (session == NULL)
		return;
	context = guild_context(self, session, guild, dungeon);
	lines = lf_society_text_or(session, id, random_variant, LF_MACRO_CONTEXT(context), fallback);
	lf_society_post_lines(session, (const gchar * const *)lines);
}

/* --- joining and leaving --- */

/* the player entity of a session, NULL without one */
static LfEntity *
player_of(LfSession *session)
{
	LfPlayer *player;

	player = session != NULL ? lf_session_get_player(session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

static void
emit_joined(
	LfGuildManager *self,
	LfGuild        *guild
){
	g_autoptr(LfHookEvent) event = NULL;
	const gchar *name;

	if (self->hooks == NULL)
		return;
	event = lf_hook_event_new(LF_HOOK_FACTION_JOINED);
	lf_hook_event_set_int(event, "faction", lf_guild_get_faction_id(guild));
	name = lf_faction_table_get_name(self->factions, lf_guild_get_faction_id(guild));
	lf_hook_event_set_string(event, "name", name != NULL ? name : "");
	lf_hook_event_set_string(event, "guild",
	                         lf_enum_to_nick(LF_TYPE_GUILD_KIND, (gint)lf_guild_get_kind(guild)));
	lf_hook_event_set_int(event, "rank", lf_guild_get_rank(guild));
	lf_hook_bus_emit(self->hooks, event);
}

/* Guild.Join plus GuildManager.AddMembership */
static void
do_join(
	LfGuildManager *self,
	LfGuild        *guild,
	guint32         now
){
	lf_guild_set_membership(guild, 0, now);
	self->membership[lf_guild_get_kind(guild)] = lf_guild_get_faction_id(guild);
	emit_joined(self, guild);
}

gboolean
lf_guild_manager_can_join(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	GError         **error
){
	LfGuild *guild;
	LfGuild *current;
	LfGuildKind kind;
	const gchar *name;
	gint reputation;
	guint i;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);
	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	guild = lf_guild_manager_get_guild(self, faction_id);
	if (guild == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "faction %d is not a guild",
		            faction_id);
		return FALSE;
	}
	kind = lf_guild_get_kind(guild);
	name = lf_faction_table_get_name(self->factions, lf_guild_get_faction_id(guild));
	if (name == NULL)
		name = "the guild";
	if (kind == LF_GUILD_KIND_THIEVES_GUILD || kind == LF_GUILD_KIND_DARK_BROTHERHOOD ||
	    kind == LF_GUILD_KIND_WITCHES_COVEN) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "%s does not take members who ask", name);
		return FALSE;
	}
	if (lf_guild_is_member(guild)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you are already a member of %s",
		            name);
		return FALSE;
	}
	current = lf_guild_manager_get_membership(self, kind);
	if (current != NULL) {
		const gchar *other;

		other = lf_faction_table_get_name(self->factions, lf_guild_get_faction_id(current));
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you already belong to %s",
		            other != NULL ? other : "another order");
		return FALSE;
	}

	/* no guild takes a member of its enemies */
	for (i = 0; i < KIND_COUNT; i++) {
		if (self->membership[i] != 0 &&
		    (lf_faction_table_is_enemy(self->factions, lf_guild_get_faction_id(guild),
		                               self->membership[i]) ||
		     lf_faction_table_is_enemy(self->factions, self->membership[i],
		                               lf_guild_get_faction_id(guild)))) {
			const gchar *enemy;

			enemy = lf_faction_table_get_name(self->factions, self->membership[i]);
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "%s will not take a member of %s", name, enemy != NULL ? enemy : "its enemies");
			return FALSE;
		}
	}

	reputation = lf_faction_table_get_reputation(self->factions, lf_guild_get_faction_id(guild));
	if (!lf_guild_is_eligible(guild, player_of(session), reputation)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            reputation < lf_guild_get_required_reputation(guild, 0)
		            ? "%s will not take you: your reputation is too low"
		            : "%s will not take you: your skills are too weak", name);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_guild_manager_join(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	GError         **error
){
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_guild_manager_can_join(self, session, faction_id, error))
		return FALSE;
	do_join(self, lf_guild_manager_get_guild(self, faction_id), lf_society_classic_now(session));
	return TRUE;
}

gboolean
lf_guild_manager_leave(
	LfGuildManager *self,
	gint            faction_id,
	gboolean        expelled
){
	LfGuild *guild;
	LfGuildKind kind;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);

	guild = lf_guild_manager_get_guild(self, faction_id);
	if (guild == NULL || !lf_guild_is_member(guild))
		return FALSE;
	kind = lf_guild_get_kind(guild);
	lf_guild_set_membership(guild, -1, 0);
	if (self->membership[kind] == lf_guild_get_faction_id(guild))
		self->membership[kind] = 0;
	g_debug("guilds: %s faction %d", expelled ? "expelled from" : "left", faction_id);
	return TRUE;
}

/* --- rank checks --- */

/* the initiation quest's guild kind, NONE when @quest is no initiation */
static LfGuildKind
initiation_kind(const gchar *quest)
{
	g_autoptr(GVariant) a = NULL;
	g_autoptr(GVariant) b = NULL;

	a = lf_society_table_node(NULL, "guilds", "initiation-quests/thieves-guild");
	b = lf_society_table_node(NULL, "guilds", "initiation-quests/dark-brotherhood");
	if (a != NULL && g_variant_is_of_type(a, G_VARIANT_TYPE_STRING) &&
	    g_ascii_strcasecmp(g_variant_get_string(a, NULL), quest) == 0)
		return LF_GUILD_KIND_THIEVES_GUILD;
	if (b != NULL && g_variant_is_of_type(b, G_VARIANT_TYPE_STRING) &&
	    g_ascii_strcasecmp(g_variant_get_string(b, NULL), quest) == 0)
		return LF_GUILD_KIND_DARK_BROTHERHOOD;
	return LF_GUILD_KIND_NONE;
}

/* the guild faction of a kind without a table id: the first faction resolving to it */
static gint
find_guild_of_kind(
	LfGuildManager *self,
	LfGuildKind     kind
){
	g_autoptr(GArray) ids = NULL;
	guint i;

	ids = lf_faction_table_get_ids(self->factions);
	for (i = 0; i < ids->len; i++) {
		gint guild_faction;

		if (resolve(self, g_array_index(ids, gint, i), &guild_faction) == kind &&
		    guild_faction != 0)
			return guild_faction;
	}
	return 0;
}

/* joins the guilds of the initiation quests won since the last update */
static void
apply_pending(
	LfGuildManager *self,
	LfSession      *session
){
	guint i;

	for (i = 0; i < self->pending->len; i++) {
		LfGuildKind kind;
		gint id;

		kind = initiation_kind((const gchar *)g_ptr_array_index(self->pending, i));
		if (kind == LF_GUILD_KIND_NONE || self->membership[kind] != 0)
			continue;
		id = find_guild_of_kind(self, kind);
		if (id != 0)
			do_join(self, ensure_guild(self, kind, id), lf_society_classic_now(session));
	}
	g_ptr_array_set_size(self->pending, 0);
}

/*
 * reveal_dungeon:
 * PlayerGPS.DiscoverRandomLocation: a random location of the current
 * region the player has not discovered becomes known (the thieves'
 * and the brotherhood's maps).  Returns its name, NULL for none.
 */
static gchar *
reveal_dungeon(LfSession *session)
{
	g_autoptr(LfRegion) region = NULL;
	g_autoptr(GArray) candidates = NULL;
	const LfLocationSummary *summaries;
	const LfLocationSummary *chosen;
	LfTravel *travel;
	LfWorld *world;
	LfMapsFile *maps;
	guint count;
	guint i;
	gint index;

	world = lf_session_get_world(session);
	travel = lf_session_get_travel(session);
	index = lf_society_current_region(session);
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	if (maps == NULL || travel == NULL || index < 0)
		return NULL;
	region = lf_maps_file_get_region(maps, (guint)index, NULL);
	if (region == NULL)
		return NULL;
	summaries = lf_region_get_locations(region, &count);
	candidates = g_array_new(FALSE, FALSE, sizeof(guint));
	for (i = 0; i < count; i++) {
		if (!lf_travel_is_discovered(travel, &summaries[i]))
			g_array_append_val(candidates, i);
	}
	if (candidates->len == 0)
		return NULL;
	chosen = &summaries[g_array_index(candidates, guint,
		lf_session_random_int_range(session, 0, (gint32)candidates->len))];
	lf_travel_discover(travel, chosen->map_pixel_x, chosen->map_pixel_y);
	return g_strdup(chosen->name);
}

/* a promotion that reveals a dungeon (TG ranks 6, 8; DB every rank) */
static gboolean
reveals_dungeon(
	LfGuild *guild,
	gint     rank
){
	g_autofree gchar *path = NULL;
	g_autoptr(GArray) ranks = NULL;
	guint i;

	path = g_strdup_printf("reveal-dungeon-ranks/%s",
	                       lf_enum_to_nick(LF_TYPE_GUILD_KIND, (gint)lf_guild_get_kind(guild)));
	ranks = lf_society_table_ints(NULL, "guilds", path);
	for (i = 0; i < ranks->len; i++) {
		if (g_array_index(ranks, gint, i) == rank)
			return TRUE;
	}
	return FALSE;
}

/*
 * expulsion_allowed:
 * M13 (U13.8): %LF_HOOK_GUILD_EXPELLING (decision; fields "faction",
 * "guild", "rank", "reason") before an expulsion; a deny keeps the
 * membership.
 */
static gboolean
expulsion_allowed(
	LfGuildManager *self,
	LfGuild        *guild,
	const gchar    *reason
){
	g_autoptr(LfHookEvent) event = NULL;

	if (self->hooks == NULL)
		return TRUE;
	event = lf_hook_event_new(LF_HOOK_GUILD_EXPELLING);
	lf_hook_event_set_int(event, "faction", lf_guild_get_faction_id(guild));
	lf_hook_event_set_string(event, "guild",
		lf_enum_to_nick(LF_TYPE_GUILD_KIND, (gint)lf_guild_get_kind(guild)));
	lf_hook_event_set_int(event, "rank", lf_guild_get_rank(guild));
	lf_hook_event_set_string(event, "reason", reason);
	return lf_hook_bus_emit(self->hooks, event);
}

/*
 * check_rank:
 * Guild.UpdateRank for one membership: 28 days after the last change
 * the rank is recomputed; a higher rank is a promotion (the hook, the
 * guild's message), a negative one an expulsion, a lower one a
 * demotion.  Returns TRUE when the rank changed.
 */
static gboolean
check_rank(
	LfGuildManager *self,
	LfSession      *session,
	LfGuild        *guild,
	guint32         now
){
	g_autofree gchar *dungeon = NULL;
	gint days;
	gint rank;
	gint fresh;
	gint previous;

	days = lf_society_table_int(NULL, "guilds", "rank-check-days", 28);
	if (!lf_guild_is_member(guild) ||
	    now / 1440u < lf_guild_get_last_rank_change(guild) / 1440u + (guint32)days)
		return FALSE;
	rank = lf_guild_get_rank(guild);
	fresh = lf_guild_calculate_rank(guild, player_of(session),
		lf_faction_table_get_reputation(self->factions, lf_guild_get_faction_id(guild)));
	if (fresh == rank)
		return FALSE;
	previous = rank;

	if (fresh > rank) {
		g_autoptr(LfHookEvent) event = NULL;
		const gchar *title;

		lf_guild_set_membership(guild, fresh, now);
		if (session != NULL && reveals_dungeon(guild, fresh))
			dungeon = reveal_dungeon(session);
		post_guild_text(self, session, guild, lf_guild_get_promotion_text(guild, fresh),
		                lf_guild_get_kind(guild) != LF_GUILD_KIND_FIGHTERS_GUILD,
		                "You have been promoted.", dungeon);
		if (self->hooks != NULL) {
			event = lf_hook_event_new(LF_HOOK_GUILD_PROMOTED);
			lf_hook_event_set_int(event, "faction", lf_guild_get_faction_id(guild));
			lf_hook_event_set_string(event, "guild",
				lf_enum_to_nick(LF_TYPE_GUILD_KIND, (gint)lf_guild_get_kind(guild)));
			lf_hook_event_set_int(event, "rank", fresh);
			lf_hook_event_set_int(event, "previous", previous);
			title = lf_guild_get_rank_title(guild, fresh);
			lf_hook_event_set_string(event, "title", title != NULL ? title : "");
			lf_hook_bus_emit(self->hooks, event);
		}
	} else if (fresh < 0 && !expulsion_allowed(self, guild, "rank")) {
		/* M13 (U13.8): a handler (the law's guild probation) keeps the
		 * member at the lowest rank; the rank is checked again later */
		lf_guild_set_membership(guild, 0, now);
	} else if (fresh < 0) {
		post_guild_text(self, session, guild,
		                (guint)lf_society_table_int(NULL, "guilds", "texts/expulsion", 0), TRUE,
		                "You have been expelled from the guild.", NULL);
		lf_guild_manager_leave(self, lf_guild_get_faction_id(guild), TRUE);
	} else {
		lf_guild_set_membership(guild, fresh, now);
		post_guild_text(self, session, guild,
		                (guint)lf_society_table_int(NULL, "guilds", "texts/demotion", 0), TRUE,
		                "You have been demoted.", NULL);
	}
	return TRUE;
}

/* the politics' own random stream (seeded from the session's seed) */
static LfRandom *
politics_random(
	LfGuildManager *self,
	LfSession      *session
){
	if (self->politics == NULL)
		self->politics = lf_random_new((guint64)lf_session_get_seed(session) ^ POLITICS_SALT);
	return self->politics;
}

/* --- the crime guilds' invitations (M7) --- */

/* the crime guild of tally @index: its table key */
static const gchar *
crime_guild_key(guint index)
{
	return index == 0 ? "thieves-guild" : "dark-brotherhood";
}

void
lf_guild_manager_tally_crime(
	LfGuildManager *self,
	LfSession      *session,
	gboolean        thieving,
	guint           amount
){
	guint index;
	gint needed;

	g_return_if_fail(LF_IS_GUILD_MANAGER(self));
	g_return_if_fail(LF_IS_SESSION(session));

	/* TallyCrimeGuildRequirements: 10 thefts, or 15 (three murders) */
	index = thieving ? 0 : 1;
	needed = thieving ? 10 : 15;
	if (self->letter_time[index] != 0 || self->crime_tally[index] == LF_GUILD_MANAGER_INVITE_SENT)
		return;
	self->crime_tally[index] = MIN(self->crime_tally[index] + (gint)amount,
	                               LF_GUILD_MANAGER_INVITE_SENT - 1);
	if (self->crime_tally[index] >= needed)
		self->letter_time[index] = lf_society_classic_now(session) + 4320u;  /* 3 days */
}

gint
lf_guild_manager_get_crime_tally(
	LfGuildManager *self,
	gboolean        thieving,
	guint32        *out_letter_time
){
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), 0);

	if (out_letter_time != NULL)
		*out_letter_time = self->letter_time[thieving ? 0 : 1];
	return self->crime_tally[thieving ? 0 : 1];
}

/*
 * start_crime_guild_quests:
 * HandleStartingCrimeGuildQuests: a letter that is due reaches a player
 * outside; the invitation is sent once and the guild's initiation quest
 * starts for the guild's faction.
 */
static void
start_crime_guild_quests(
	LfGuildManager *self,
	LfSession      *session,
	guint32         now
){
	LfQuestMachine *machine;
	LfQuestLibrary *library;
	guint i;

	machine = lf_session_get_quest_machine(session);
	library = lf_session_get_quest_library(session);
	for (i = 0; i < 2; i++) {
		g_autoptr(GVariant) name = NULL;
		g_autoptr(LfQuest) quest = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *path = NULL;
		gint faction;

		if (self->crime_tally[i] == LF_GUILD_MANAGER_INVITE_SENT || self->letter_time[i] == 0 ||
		    self->letter_time[i] >= now ||
		    lf_world_get_space(lf_session_get_world(session)) != LF_SPACE_EXTERIOR)
			continue;
		self->crime_tally[i] = LF_GUILD_MANAGER_INVITE_SENT;
		self->letter_time[i] = 0;
		path = g_strdup_printf("initiation-quests/%s", crime_guild_key(i));
		name = lf_society_table_node(NULL, "guilds", path);
		if (machine == NULL || library == NULL || name == NULL ||
		    !g_variant_is_of_type(name, G_VARIANT_TYPE_STRING))
			continue;
		quest = lf_quest_library_load(library, g_variant_get_string(name, NULL), &error);
		if (quest == NULL) {
			g_message("guilds: the %s's invitation: %s", crime_guild_key(i), error->message);
			continue;
		}
		g_free(path);
		path = g_strdup_printf("faction-ids/%s", crime_guild_key(i));
		faction = (gint)lf_society_table_int(NULL, "guilds", path, 0);
		lf_quest_set_faction_id(quest, faction);
		if (lf_quest_machine_start_quest(machine, quest, &error) == 0)
			g_message("guilds: the %s's initiation did not start: %s", crime_guild_key(i),
			          error->message);
	}
}

guint
lf_guild_manager_update(
	LfGuildManager *self,
	LfSession      *session
){
	guint32 now;
	guint changes;
	guint i;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), 0);
	g_return_val_if_fail(LF_IS_SESSION(session), 0);

	/* the player's social standing, the rank titles once */
	lf_faction_table_set_player(self->factions, lf_session_get_player(session));
	if (lf_session_get_buildings(session) != NULL)
		lf_building_directory_attach(lf_session_get_buildings(session), session);
	if (!self->names_tried)
		lf_guild_manager_load_names(self, lf_session_get_vfs(session));

	now = lf_society_classic_now(session);
	if (self->pending->len > 0)
		apply_pending(self, session);
	lf_faction_table_advance(self->factions, now, politics_random(self, session));
	if (self->letter_time[0] != 0 || self->letter_time[1] != 0)
		start_crime_guild_quests(self, session, now);

	changes = 0;
	for (i = 1; i < KIND_COUNT; i++) {
		LfGuild *guild;

		guild = lf_guild_manager_get_membership(self, (LfGuildKind)i);
		if (guild != NULL && check_rank(self, session, guild, now))
			changes++;
	}
	return changes;
}

/* --- NPC services --- */

GArray *
lf_guild_manager_get_npc_services(
	LfGuildManager *self,
	gint            npc_faction_id
){
	g_autofree gchar *path = NULL;
	g_autoptr(GVariant) row = NULL;
	GArray *services;
	const LfFactionData *data;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), NULL);

	services = g_array_new(FALSE, FALSE, sizeof(LfGuildService));
	path = g_strdup_printf("npc-services/%d", npc_faction_id);
	row = lf_society_table_node(NULL, "guilds", path);
	if (row != NULL) {
		const gchar *nick;
		gint value;

		nick = lf_society_variant_string(row, "service");
		if (nick != NULL && lf_enum_from_nick(LF_TYPE_GUILD_SERVICE, nick, &value)) {
			LfGuildService service;

			service = (LfGuildService)value;
			g_array_append_val(services, service);
		}
		return services;
	}

	/* DaggerfallWitchesCovenPopupWindow: daedra summoning and quests */
	data = lf_faction_table_get_faction(self->factions, npc_faction_id);
	if (data != NULL && (data->type == (gint)LF_FACTION_TYPE_WITCHES_COVEN ||
	                     data->ggroup == (gint)LF_GUILD_GROUP_WITCHES)) {
		LfGuildService service;

		service = LF_GUILD_SERVICE_DAEDRA_SUMMONING;
		g_array_append_val(services, service);
		service = LF_GUILD_SERVICE_QUESTS;
		g_array_append_val(services, service);
	}
	return services;
}

/* the "none" row of service-ranks: what a visitor without a guild may use */
static gboolean
visitor_may(LfGuildService service)
{
	g_autofree gchar *path = NULL;

	path = g_strdup_printf("service-ranks/none/%s",
	                       lf_enum_to_nick(LF_TYPE_GUILD_SERVICE, (gint)service));
	return lf_society_table_int(NULL, "guilds", path, LF_GUILD_RANK_NEVER) < 0;
}

/*
 * lf_guild_manager_check_service:
 * DoGuildService's CanAccessService: a member by its rank, a visitor by
 * the guild's "any rank" services (temples train anyone; a member of
 * another temple is a visitor here, as GetGuild(HolyOrder, building)
 * answers); without a guild, the non-member guild's services.
 */
gboolean
lf_guild_manager_check_service(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	LfGuildService   service,
	GError         **error
){
	LfGuild *guild;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	guild = lf_guild_manager_get_guild(self, faction_id);
	/* gaps (G10): law.probation-effects: a guild you are on probation with withholds its services */
	if (guild != NULL && lf_guild_is_member(guild) && session != NULL && lf_session_get_config(session) != NULL) {
		gboolean effects;
		LfLaw *law;

		effects = FALSE;
		g_object_get(lf_session_get_config(session), "law-probation-effects", &effects, NULL);
		law = effects ? lf_law_get_for_session(session) : NULL;
		if (law != NULL && lf_law_get_probation(law, faction_id) > 0.0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "you are on probation: the guild withholds its services until it ends");
			return FALSE;
		}
	}
	if (guild == NULL) {
		if (visitor_may(service))
			return TRUE;
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "this service is for members only");
		return FALSE;
	}
	if (lf_guild_can_access_service(guild, service))
		return TRUE;
	if (lf_guild_is_member(guild) && lf_guild_offers_service(guild, service))
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "your rank is too low for this service");
	else if (lf_guild_offers_service(guild, service))
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "this service is for members only");
	else
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the guild does not offer this service");
	return FALSE;
}

/* --- visiting --- */

guint
lf_guild_manager_visit(
	LfGuildManager *self,
	LfSession      *session,
	gint            faction_id
){
	LfGuild *guild;
	LfEntity *player;
	guint result;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), 0);
	g_return_val_if_fail(LF_IS_SESSION(session), 0);

	result = 0;
	guild = lf_guild_manager_get_guild(self, faction_id);
	player = player_of(session);
	if (guild == NULL || player == NULL)
		return 0;
	check_rank(self, session, guild, lf_society_classic_now(session));

	/* free healing and the offer to restore attributes (temples) */
	if (lf_guild_free_healing(guild)) {
		LfEffectManager *effects;

		if (lf_entity_get_health(player) < lf_entity_get_max_health(player)) {
			lf_entity_set_health(player, lf_entity_get_max_health(player));
			post_guild_text(self, session, guild,
			                (guint)lf_society_table_int(NULL, "guilds", "texts/free-healing", 0),
			                FALSE, "You are healed.", NULL);
			result |= LF_GUILD_VISIT_HEALED;
		}
		effects = lf_entity_get_effects(player);
		if (effects != NULL && lf_effect_manager_has_damaged_attributes(effects))
			result |= LF_GUILD_VISIT_DAMAGED_ATTRIBUTES;
	}

	/* MagesGuild.FreeMagickaRecharge: members whose career does not
	 * regenerate magicka */
	if (lf_guild_get_kind(guild) == LF_GUILD_KIND_MAGES_GUILD && lf_guild_is_member(guild)) {
		LfCareer *career;

		career = lf_entity_get_career(player);
		if (career != NULL && career->no_regen_spell_points &&
		    lf_entity_get_magicka(player) < lf_entity_get_max_magicka(player)) {
			lf_entity_set_magicka(player, lf_entity_get_max_magicka(player));
			post_guild_text(self, session, guild,
			                (guint)lf_society_table_int(NULL, "guilds", "texts/sorcerer-recharge", 0),
			                TRUE, "Your magicka is restored.", NULL);
			result |= LF_GUILD_VISIT_MAGICKA;
		}
	}
	return result;
}

void
lf_guild_manager_restore_attributes(
	LfGuildManager *self,
	LfSession      *session
){
	LfEntity *player;
	LfEffectManager *effects;

	g_return_if_fail(LF_IS_GUILD_MANAGER(self));
	g_return_if_fail(LF_IS_SESSION(session));

	player = player_of(session);
	effects = player != NULL ? lf_entity_get_effects(player) : NULL;
	if (effects != NULL)
		lf_effect_manager_cure_all_attributes(effects);
}

/* --- prices --- */

/* FormulaHelper.CalculateCost (the regional price adjustment is the economy's) */
static gint
calculate_cost(
	gint base,
	gint quality
){
	gint cost;

	cost = MAX(base, 1);
	return 2 * (cost * (quality - 10) / 100 + cost);
}

/* FormulaHelper.CalculateTradePrice, buying: the player's Mercantile and Personality */
static gint
trade_price_buying(
	LfEntity *player,
	gint      cost,
	gint      quality
){
	gint merchant;
	gint mercantile;
	gint personality;
	gint delta_mercantile;
	gint delta_personality;

	merchant = 5 * (quality - 10) + 50;
	mercantile = player != NULL ? lf_entity_get_skill(player, LF_SKILL_MERCANTILE) : 0;
	personality = player != NULL ? lf_entity_get_attribute(player, LF_ATTRIBUTE_PERSONALITY) : 50;
	delta_mercantile = ((merchant << 8) / 200 + 128) * (((100 - mercantile) << 8) / 200 + 128) >> 8;
	delta_personality = ((merchant << 8) / 200 + 128) * (((100 - personality) << 8) / 200 + 128) >>
	                    8 << 6;
	return ((((192 * delta_mercantile) >> 8) + (delta_personality >> 8)) * cost) >> 8;
}

/* the number of diseases to cure (DFU adds a pending vampirism or lycanthropy) */
static gint
disease_count(LfEntity *player)
{
	LfEffectManager *effects;

	effects = player != NULL ? lf_entity_get_effects(player) : NULL;
	if (effects == NULL)
		return 0;
	return (gint)lf_effect_manager_count_bundles(effects, LF_BUNDLE_TYPE_DISEASE);
}

gint
lf_guild_manager_get_cure_price(
	LfGuildManager *self,
	LfSession      *session,
	gint            faction_id,
	gint            quality
){
	LfGuild *guild;
	LfEntity *player;
	gint diseases;
	gint holiday;
	gint cost;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), -1);
	g_return_val_if_fail(LF_IS_SESSION(session), -1);

	player = player_of(session);
	diseases = disease_count(player);
	if (diseases <= 0)
		return -1;

	/* free on South Wind's Prayer and the harvest festivals */
	holiday = lf_society_holiday_id(lf_society_classic_now(session),
	                                lf_society_current_region(session));
	if (holiday != 0 && (holiday == lf_society_holiday_named("south-winds-prayer") ||
	                     holiday == lf_society_holiday_named("first-harvest") ||
	                     holiday == lf_society_holiday_named("second-harvest")))
		return 0;

	cost = lf_society_table_int(NULL, "guilds", "cure/per-disease", 250) * diseases;
	guild = lf_guild_manager_get_guild(self, faction_id);
	if (guild != NULL)
		cost = lf_guild_reduced_cure_cost(guild, cost);
	cost = calculate_cost(cost, CLAMP(quality, 1, 20));
	if (holiday != 0 && holiday == lf_society_holiday_named("north-winds-festival"))
		cost /= 2;
	return trade_price_buying(player, cost, CLAMP(quality, 1, 20));
}

gboolean
lf_guild_manager_cure(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	gint             quality,
	GError         **error
){
	LfEntity *player;
	LfEffectManager *effects;
	gint price;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_guild_manager_check_service(self, session, faction_id, LF_GUILD_SERVICE_CURE_DISEASE,
	                                    error))
		return FALSE;
	price = lf_guild_manager_get_cure_price(self, session, faction_id, quality);
	player = player_of(session);
	if (price < 0 || player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you are not diseased");
		return FALSE;
	}
	if (lf_entity_get_gold(player) < price) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "the cure costs %d gold; you have not enough", price);
		return FALSE;
	}
	lf_entity_set_gold(player, lf_entity_get_gold(player) - price);
	effects = lf_entity_get_effects(player);
	if (effects != NULL)
		lf_effect_manager_cure_all_diseases(effects);
	return TRUE;
}

gboolean
lf_guild_manager_donate(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	gint             amount,
	GError         **error
){
	LfEntity *player;
	LfGuild *guild;
	gint deity;
	gint reputation;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	player = player_of(session);
	if (amount < 1 || player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "nothing to give");
		return FALSE;
	}
	if (lf_entity_get_gold(player) < amount) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you do not have %d gold", amount);
		return FALSE;
	}
	lf_entity_set_gold(player, lf_entity_get_gold(player) - amount);

	/* the deity of the temple (Temple.GetDivine) */
	guild = lf_guild_manager_get_guild(self, faction_id);
	deity = guild != NULL && lf_guild_get_kind(guild) == LF_GUILD_KIND_TEMPLE
	        ? lf_guild_get_faction_id(guild) : faction_id;
	reputation = ABS(lf_faction_table_get_reputation(self->factions, deity));
	if (lf_session_random_int_range(session, 1, 101) <= 2 * amount / MAX(reputation, 1) + 1)
		lf_faction_table_change_reputation(self->factions, deity, 1, FALSE, "donation");
	return TRUE;
}

/* --- Daedra summoning --- */

/* the daedra table's row @index, NULL outside */
static GVariant *
daedra_row(gint index)
{
	g_autofree gchar *path = NULL;
	g_autoptr(GVariant) node = NULL;

	path = g_strdup_printf("daedra/%d", index);
	node = lf_society_table_node(NULL, "guilds", path);
	if (node == NULL)
		return NULL;
	if (g_variant_is_of_type(node, G_VARIANT_TYPE_VARIANT))
		return g_variant_get_variant(node);
	return g_variant_ref(node);
}

static gint
daedra_count(void)
{
	g_autoptr(GVariant) node = NULL;

	node = lf_society_table_node(NULL, "guilds", "daedra");
	return node != NULL ? (gint)g_variant_n_children(node) : 0;
}

/* DaedraSummoningService's choice: the row index, -1 for none today */
static gint
choose_daedra(
	LfGuildManager *self,
	LfSession      *session,
	gint            summoner
){
	const LfFactionData *data;
	LfWorldTime *clock;
	gint day;
	gint count;
	gint i;

	data = lf_faction_table_get_faction(self->factions, summoner);
	clock = lf_session_get_world_time(session);
	if (data == NULL || clock == NULL)
		return -1;
	day = (gint)lf_world_time_get_day_of_year(clock);
	count = daedra_count();
	if (summoner == lf_society_table_int(NULL, "guilds", "faction-ids/glenmoril-witches", 419))
		return count > 0 ? 0 : -1;
	if (data->type == (gint)LF_FACTION_TYPE_WITCHES_COVEN) {
		/* one prince of the day per coven visit, remembered for the day */
		if (self->summon_day != day || self->summon_index <= 0) {
			self->summon_index = count > 1 ? lf_session_random_int_range(session, 1, count) : 0;
			self->summon_day = day;
		}
		return self->summon_index;
	}
	for (i = 0; i < count; i++) {
		g_autoptr(GVariant) row = NULL;

		row = daedra_row(i);
		if (lf_society_variant_int(row, "day", -1) == day)
			return i;
	}
	return -1;
}

gboolean
lf_guild_manager_get_summoning(
	LfGuildManager *self,
	LfSession      *session,
	gint            summoner_faction_id,
	gint           *daedra_faction_id,
	gint           *cost
){
	g_autoptr(GVariant) row = NULL;
	gint index;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	index = choose_daedra(self, session, summoner_faction_id);
	row = index >= 0 ? daedra_row(index) : NULL;
	if (daedra_faction_id != NULL)
		*daedra_faction_id = row != NULL ? lf_society_variant_int(row, "faction", 0) : 0;
	if (cost != NULL)
		*cost = lf_society_table_int(NULL, "guilds", "summoning/base-cost", 200000) -
		        lf_faction_table_get_reputation(self->factions, summoner_faction_id) *
		        lf_society_table_int(NULL, "guilds", "summoning/cost-per-reputation", 1000);
	return row != NULL;
}

/* the weather the prince favours holds now */
static gboolean
weather_bonus(
	LfSession   *session,
	const gchar *bonus
){
	LfWeather *weather;
	LfWeatherType type;

	if (bonus == NULL || strcmp(bonus, "none") == 0)
		return TRUE;
	weather = lf_session_get_weather(session);
	if (weather == NULL)
		return FALSE;
	type = lf_weather_get_weather(weather);
	if (strcmp(bonus, "rain") == 0)
		return type == LF_WEATHER_TYPE_RAIN || type == LF_WEATHER_TYPE_THUNDER;
	if (strcmp(bonus, "thunder") == 0)
		return type == LF_WEATHER_TYPE_THUNDER;
	return FALSE;
}

/* GameObjectHelper.CreateFoeSpawner: daedric foes beside the player */
static void
spawn_daedric_foes(LfSession *session)
{
	g_autoptr(GArray) foes = NULL;
	LfEntityManager *entities;
	gfloat feet[3];
	gint count;
	gint i;

	entities = lf_session_get_entities(session);
	foes = lf_society_table_ints(NULL, "guilds", "daedric-foes");
	if (entities == NULL || foes->len == 0)
		return;
	lf_session_get_player_position(session, feet);
	count = lf_session_random_int_range(session,
	                                    lf_society_table_int(NULL, "guilds", "daedric-foes-min", 1),
	                                    lf_society_table_int(NULL, "guilds", "daedric-foes-max", 3) + 1);
	for (i = 0; i < count; i++) {
		g_autoptr(GError) error = NULL;
		gfloat spot[3];
		gint mobile;

		mobile = g_array_index(foes, gint, lf_session_random_int_range(session, 0, (gint32)foes->len));
		spot[0] = feet[0] + (gfloat)(i + 1) * 2.0f;
		spot[1] = feet[1];
		spot[2] = feet[2] + 2.0f;
		if (lf_entity_manager_spawn_enemy(entities, mobile, spot, &error) == NULL)
			g_debug("guilds: daedric foe %d: %s", mobile, error->message);
	}
}

gint
lf_guild_manager_summon(
	LfGuildManager  *self,
	LfSession       *session,
	gint             summoner_faction_id,
	gchar          **quest,
	GError         **error
){
	g_autoptr(GVariant) row = NULL;
	LfEntity *player;
	LfWeather *weather;
	const LfFactionData *summoner;
	gint index;
	gint cost;
	gint daedra;
	gint sheogorath;
	gint chance;
	gint flag;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), -1);
	g_return_val_if_fail(LF_IS_SESSION(session), -1);
	g_return_val_if_fail(error == NULL || *error == NULL, -1);

	if (quest != NULL)
		*quest = NULL;
	player = player_of(session);
	index = choose_daedra(self, session, summoner_faction_id);
	if (index < 0 || player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "no prince can be summoned today");
		return -1;
	}
	lf_guild_manager_get_summoning(self, session, summoner_faction_id, NULL, &cost);
	if (lf_entity_get_gold(player) < cost) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "the summoning costs %d gold; you have not enough", cost);
		return -1;
	}
	lf_entity_set_gold(player, lf_entity_get_gold(player) - cost);

	/* Sheogorath may come instead */
	weather = lf_session_get_weather(session);
	sheogorath = weather != NULL && lf_weather_get_weather(weather) == LF_WEATHER_TYPE_THUNDER
	             ? lf_society_table_int(NULL, "guilds", "summoning/sheogorath-storm-chance", 15)
	             : lf_society_table_int(NULL, "guilds", "summoning/sheogorath-chance", 5);
	if (lf_session_random_int_range(session, 1, 101) <= sheogorath)
		index = lf_society_table_int(NULL, "guilds", "summoning/sheogorath-index", 8);
	row = daedra_row(index);
	daedra = lf_society_variant_int(row, "faction", 0);

	/* the roll: 30 + the prince's reputation + 30 in the favoured weather */
	chance = lf_society_table_int(NULL, "guilds", "summoning/base-chance", 30) +
	         lf_faction_table_get_reputation(self->factions, daedra) +
	         (weather_bonus(session, lf_society_variant_string(row, "bonus"))
	          ? lf_society_table_int(NULL, "guilds", "summoning/weather-bonus", 30) : 0);
	if (lf_session_random_int_range(session, 1, 101) > chance) {
		summoner = lf_faction_table_get_faction(self->factions, summoner_faction_id);
		if (summoner != NULL && summoner->ggroup == (gint)LF_GUILD_GROUP_WITCHES)
			spawn_daedric_foes(session);
		return LF_GUILD_SUMMON_FAILED;
	}
	flag = lf_society_table_int(NULL, "guilds", "faction-flags/summoned", 0x40);
	if (lf_faction_table_get_flag(self->factions, daedra, flag))
		return LF_GUILD_SUMMON_BEFORE;
	lf_faction_table_set_flag(self->factions, daedra, flag, TRUE);
	if (quest != NULL && lf_society_variant_string(row, "quest") != NULL)
		*quest = g_strdup(lf_society_variant_string(row, "quest"));
	return LF_GUILD_SUMMON_QUEST;
}

/* --- teleportation --- */

gboolean
lf_guild_manager_teleport(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	const gchar     *region_name,
	const gchar     *location_name,
	GError         **error
){
	g_autoptr(LfRegion) region = NULL;
	const LfLocationSummary *summary;
	LfEncounters *encounters;
	LfTravel *travel;
	LfWorld *world;
	LfMapsFile *maps;
	guint region_index;
	guint location_index;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(location_name != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_guild_manager_check_service(self, session, faction_id, LF_GUILD_SERVICE_TELEPORT,
	                                    error))
		return FALSE;
	world = lf_session_get_world(session);
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	travel = lf_session_get_travel(session);
	if (maps == NULL ||
	    !lf_maps_file_find_location(maps, region_name, location_name, &region_index,
	                                &location_index, error))
		return FALSE;
	region = lf_maps_file_get_region(maps, region_index, error);
	if (region == NULL)
		return FALSE;
	summary = lf_region_get_location(region, location_index);
	if (summary == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no location %s", location_name);
		return FALSE;
	}
	if (travel != NULL && !lf_travel_is_discovered(travel, summary)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you do not know where %s is",
		            location_name);
		return FALSE;
	}
	if (!lf_world_teleport_map_pixel(world, summary->map_pixel_x, summary->map_pixel_y,
	                                 LF_ARRIVAL_RANDOM_START_MARKER, error))
		return FALSE;
	encounters = lf_session_get_encounters(session);
	if (encounters != NULL)
		lf_encounters_prevent_spawns(encounters, session);
	return TRUE;
}

/* --- knightly orders --- */

/* the player's own order for a knightly service, or an error */
static LfGuild *
own_order(
	LfGuildManager  *self,
	gint             faction_id,
	GError         **error
){
	LfGuild *guild;

	guild = lf_guild_manager_get_guild(self, faction_id);
	if (guild == NULL || lf_guild_get_kind(guild) != LF_GUILD_KIND_KNIGHTLY_ORDER ||
	    !lf_guild_is_member(guild)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "this service is for members only");
		return NULL;
	}
	return guild;
}

GPtrArray *
lf_guild_manager_offer_armor(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	GError         **error
){
	g_autoptr(GPtrArray) items = NULL;
	LfItemTemplateTable *templates;
	LfEntity *player;
	LfGuild *guild;
	gint mask;
	gint count;
	gint first;
	gint last;
	gint i;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	guild = own_order(self, faction_id, error);
	if (guild == NULL)
		return NULL;
	mask = LF_GUILD_FLAG_ARMOR_START << lf_guild_get_rank(guild);
	if ((lf_guild_get_flags(guild) & mask) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "you already received the armor of your rank");
		return NULL;
	}
	templates = lf_session_get_item_templates(session);
	player = player_of(session);
	if (templates == NULL || player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no item templates (FALL.EXE)");
		return NULL;
	}

	/* 3 .. 6 pieces of the rank's material.  The range excludes its end,
	 * so [min, max + 1) is already min .. max; looping while i <= count
	 * handed out one piece too many (4 .. 7). */
	first = lf_society_table_int(NULL, "guilds", "knight-armor/first-template", 102);
	last = lf_society_table_int(NULL, "guilds", "knight-armor/last-template", 108);
	count = lf_session_random_int_range(session,
		lf_society_table_int(NULL, "guilds", "knight-armor/min-pieces", 3),
		lf_society_table_int(NULL, "guilds", "knight-armor/max-pieces", 6) + 1);
	items = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < count; i++) {
		LfItem *item;

		item = lf_item_builder_create_armor(templates,
			lf_session_random_int_range(session, first, last + 1),
			LF_ITEM_ARMOR_PLATE_BASE + lf_guild_get_rank(guild),
			lf_entity_get_gender(player), lf_session_get_random(session), error);
		if (item == NULL)
			return NULL;
		g_ptr_array_add(items, item);
	}
	return g_steal_pointer(&items);
}

gboolean
lf_guild_manager_take_armor(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	LfItem          *item,
	GError         **error
){
	LfEntity *player;
	LfGuild *guild;
	gint mask;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	guild = own_order(self, faction_id, error);
	if (guild == NULL)
		return FALSE;
	mask = LF_GUILD_FLAG_ARMOR_START << lf_guild_get_rank(guild);
	player = player_of(session);
	if ((lf_guild_get_flags(guild) & mask) != 0 || player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "you already received the armor of your rank");
		return FALSE;
	}
	lf_item_collection_add(lf_entity_get_items(player), item);
	lf_guild_set_flags(guild, lf_guild_get_flags(guild) | mask);
	return TRUE;
}

gboolean
lf_guild_manager_receive_house(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	GError         **error
){
	LfEconomy *economy;
	LfBank *bank;
	LfGuild *guild;
	gint region;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	guild = own_order(self, faction_id, error);
	if (guild == NULL)
		return FALSE;
	if (lf_guild_get_rank(guild) < lf_society_table_int(NULL, "guilds", "benefits/knightly-order/house", 9)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "the order gives houses to its highest rank only");
		return FALSE;
	}
	if ((lf_guild_get_flags(guild) & LF_GUILD_FLAG_HOUSE) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the order gave you a house already");
		return FALSE;
	}
	economy = lf_session_get_economy(session);
	bank = economy != NULL ? lf_economy_get_bank(economy) : NULL;
	region = lf_society_current_region(session);
	if (bank == NULL || region < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "there is no house to give here");
		return FALSE;
	}
	if (lf_bank_owns_house(bank, region)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you already own a house here");
		return FALSE;
	}
	if (!lf_bank_transact(bank, session, LF_BANK_TRANSACTION_BUY_HOUSE, region, 0, error))
		return FALSE;
	lf_guild_set_flags(guild, lf_guild_get_flags(guild) | LF_GUILD_FLAG_HOUSE);
	return TRUE;
}

/* --- training --- */

gint
lf_guild_manager_get_training_price(
	LfGuildManager *self,
	LfSession      *session,
	gint            faction_id
){
	LfGuild *guild;
	LfEntity *player;
	gint level;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), 0);

	player = player_of(session);
	level = player != NULL ? lf_entity_get_level(player) : 1;
	guild = lf_guild_manager_get_guild(self, faction_id);
	if (guild == NULL)
		return lf_society_table_int(NULL, "guilds", "training/non-member-cost", 400) * MAX(level, 1);
	return lf_guild_get_training_price(guild, level);
}

GArray *
lf_guild_manager_get_training_skills(
	LfGuildManager *self,
	gint            faction_id
){
	LfGuild *guild;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), NULL);

	guild = lf_guild_manager_get_guild(self, faction_id);
	if (guild == NULL)
		return g_array_new(FALSE, FALSE, sizeof(LfSkill));
	return lf_guild_get_training_skills(guild);
}

/* --- reset and saves --- */

void
lf_guild_manager_reset(LfGuildManager *self)
{
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_GUILD_MANAGER(self));

	g_hash_table_iter_init(&iter, self->guilds);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		lf_guild_set_membership(LF_GUILD(value), -1, 0);
	memset(self->membership, 0, sizeof(self->membership));
	g_ptr_array_set_size(self->pending, 0);
	self->summon_index = 0;
	self->summon_day = 0;
	memset(self->crime_tally, 0, sizeof(self->crime_tally));
	memset(self->letter_time, 0, sizeof(self->letter_time));
	self->bards_rank = -1;
	g_clear_object(&self->politics);
}

GVariant *
lf_guild_manager_save_state(LfGuildManager *self)
{
	GVariantBuilder builder;
	GVariantBuilder memberships;
	GVariantBuilder flags;
	GVariantBuilder pending;
	guint i;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), NULL);

	g_variant_builder_init(&memberships, G_VARIANT_TYPE("a(iix)"));
	g_variant_builder_init(&flags, G_VARIANT_TYPE("a(ii)"));
	for (i = 1; i < KIND_COUNT; i++) {
		LfGuild *guild;

		guild = lf_guild_manager_get_membership(self, (LfGuildKind)i);
		if (guild == NULL)
			continue;
		g_variant_builder_add(&memberships, "(iix)", lf_guild_get_faction_id(guild),
		                      lf_guild_get_rank(guild),
		                      (gint64)lf_guild_get_last_rank_change(guild));
		if (lf_guild_get_flags(guild) != 0)
			g_variant_builder_add(&flags, "(ii)", lf_guild_get_faction_id(guild),
			                      lf_guild_get_flags(guild));
	}
	g_variant_builder_init(&pending, G_VARIANT_TYPE("as"));
	for (i = 0; i < self->pending->len; i++)
		g_variant_builder_add(&pending, "s", (const gchar *)g_ptr_array_index(self->pending, i));

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_uint32(LF_GUILD_MANAGER_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "memberships", g_variant_builder_end(&memberships));
	g_variant_builder_add(&builder, "{sv}", "flags", g_variant_builder_end(&flags));
	g_variant_builder_add(&builder, "{sv}", "summon",
	                      g_variant_new("(ii)", self->summon_index, self->summon_day));
	g_variant_builder_add(&builder, "{sv}", "pending", g_variant_builder_end(&pending));
	g_variant_builder_add(&builder, "{sv}", "crime-guilds",
	                      g_variant_new("(iuiu)", self->crime_tally[0], self->letter_time[0],
	                                    self->crime_tally[1], self->letter_time[1]));
	if (self->politics != NULL) {
		g_autoptr(GVariant) state = NULL;

		state = lf_random_get_state(self->politics);
		g_variant_builder_add(&builder, "{sv}", "politics-random", state);
	}
	/* absent when not a member, so an older save stays classic */
	if (self->bards_rank >= 0)
		g_variant_builder_add(&builder, "{sv}", "bards-rank",
		                      g_variant_new_int32(self->bards_rank));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * lf_guild_manager_restore_state:
 * Validates the members' types, resets, then applies; a membership of
 * a faction that is no guild (other data) is skipped.
 */
gboolean
lf_guild_manager_restore_state(
	LfGuildManager  *self,
	GVariant        *state,
	GError         **error
){
	g_autoptr(GVariant) memberships = NULL;
	g_autoptr(GVariant) flags = NULL;
	g_autoptr(GVariant) summon = NULL;
	g_autoptr(GVariant) pending = NULL;
	g_autoptr(GVariant) random_state = NULL;
	g_autoptr(GVariant) crime = NULL;
	GVariantIter iter;
	guint32 version;
	gint faction;
	gint rank;
	gint64 last;
	gint value;
	const gchar *quest;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	lf_guild_manager_reset(self);
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "guilds: state is not a{sv}");
		return FALSE;
	}
	if (!g_variant_lookup(state, "version", "u", &version)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "guilds: no version");
		return FALSE;
	}
	if (version != LF_GUILD_MANAGER_STATE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE, "guilds: state version %u, expected %u",
		            version, LF_GUILD_MANAGER_STATE_VERSION);
		return FALSE;
	}
	memberships = g_variant_lookup_value(state, "memberships", NULL);
	flags = g_variant_lookup_value(state, "flags", NULL);
	summon = g_variant_lookup_value(state, "summon", NULL);
	pending = g_variant_lookup_value(state, "pending", NULL);
	random_state = g_variant_lookup_value(state, "politics-random", NULL);
	crime = g_variant_lookup_value(state, "crime-guilds", NULL);
	if ((memberships != NULL && !g_variant_is_of_type(memberships, G_VARIANT_TYPE("a(iix)"))) ||
	    (crime != NULL && !g_variant_is_of_type(crime, G_VARIANT_TYPE("(iuiu)"))) ||
	    (flags != NULL && !g_variant_is_of_type(flags, G_VARIANT_TYPE("a(ii)"))) ||
	    (summon != NULL && !g_variant_is_of_type(summon, G_VARIANT_TYPE("(ii)"))) ||
	    (pending != NULL && !g_variant_is_of_type(pending, G_VARIANT_TYPE("as")))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "guilds: malformed state");
		return FALSE;
	}

	if (memberships != NULL) {
		g_variant_iter_init(&iter, memberships);
		while (g_variant_iter_next(&iter, "(iix)", &faction, &rank, &last)) {
			LfGuild *guild;

			guild = lf_guild_manager_get_guild(self, faction);
			if (guild == NULL || rank < 0)
				continue;
			lf_guild_set_membership(guild, rank, (guint32)CLAMP(last, 0, (gint64)G_MAXUINT32));
			self->membership[lf_guild_get_kind(guild)] = lf_guild_get_faction_id(guild);
		}
	}
	if (flags != NULL) {
		g_variant_iter_init(&iter, flags);
		while (g_variant_iter_next(&iter, "(ii)", &faction, &value)) {
			LfGuild *guild;

			guild = lf_guild_manager_get_guild(self, faction);
			if (guild != NULL && lf_guild_is_member(guild))
				lf_guild_set_flags(guild, value);
		}
	}
	if (summon != NULL)
		g_variant_get(summon, "(ii)", &self->summon_index, &self->summon_day);
	if (pending != NULL) {
		g_variant_iter_init(&iter, pending);
		while (g_variant_iter_next(&iter, "&s", &quest))
			g_ptr_array_add(self->pending, g_strdup(quest));
	}
	if (crime != NULL) {
		g_variant_get(crime, "(iuiu)", &self->crime_tally[0], &self->letter_time[0],
		              &self->crime_tally[1], &self->letter_time[1]);
		self->crime_tally[0] = CLAMP(self->crime_tally[0], 0, LF_GUILD_MANAGER_INVITE_SENT);
		self->crime_tally[1] = CLAMP(self->crime_tally[1], 0, LF_GUILD_MANAGER_INVITE_SENT);
	}
	/* reset already set -1; a save with no key stays not a member */
	{
		gint rank;

		if (g_variant_lookup(state, "bards-rank", "i", &rank))
			self->bards_rank = rank < 0 ? -1 : rank;
	}
	if (random_state != NULL) {
		self->politics = lf_random_new(0);
		if (!lf_random_set_state(self->politics, random_state, NULL))
			g_clear_object(&self->politics);
	}
	return TRUE;
}

gint
lf_guild_manager_get_bards_rank(LfGuildManager *self)
{
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), -1);

	return self->bards_rank;
}

void
lf_guild_manager_set_bards_rank(
	LfGuildManager *self,
	gint            rank
){
	g_return_if_fail(LF_IS_GUILD_MANAGER(self));

	self->bards_rank = rank < 0 ? -1 : rank;
}
