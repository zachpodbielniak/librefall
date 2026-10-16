/*
 * lf-faction-table.c - the factions of FACTION.TXT with the player's reputation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.2 (m6-society).  Ports Daggerfall Unity's PersistentFactionData
 * (reputation, propagation, power, flags, allies and enemies, the
 * relation queries) and the faction part of
 * PlayerEntity.RegionPowerAndConditionsUpdate (power every 7 days,
 * alliances, rivalries and rulers every 38 days); FactionFile's ruler
 * seeds (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop).
 * The numbers (questor and generic faction ids, the politics periods)
 * come from data/tables/guilds.yaml.
 *
 * The table copies every faction of the file into its own entry (the
 * run-time values change, the file stays as read for reset() and for
 * the save's "differs from the file" test).  Children are linked by
 * the parent field, in file order.
 */

#include "librefall.h"
#include "society/lf-society-private.h"

#include <string.h>

/* propagation never nests deeper than the knightly order / temple hops */
#define PROPAGATE_DEPTH_MAX (4)

/* one faction's run-time record */
typedef struct {
	LfFactionData  data;              /* name owned */
	GArray        *children;          /* gint, file order */
	gint           ruler_power_bonus; /* FactionFile: 20 .. 70 */
	guint32        ruler_name_seed;
	gint           file_index;        /* position in the file */
} Entry;

struct _LfFactionTable {
	GObject         parent_instance;

	LfFactionFile  *file;      /* owned, nullable */
	LfHookBus      *hooks;     /* owned, nullable */
	GWeakRef        player;    /* the social group standing */

	GHashTable     *entries;   /* gint id -> Entry* */
	GArray         *order;     /* gint ids, file order */
	GHashTable     *names;     /* lower-case name -> gint id (first wins) */

	gint            legal[LF_REGION_COUNT];
	guint32         politics_time;   /* classic minute of the last advance */
	gboolean        politics_started;

	/* guilds.yaml numbers */
	gint            dark_brotherhood;
	gint            generic_temple;
	gint            generic_knightly_order;
	GArray         *questors;   /* the factions changed in full */
	GArray         *excluded;   /* not part of the politics */
};

G_DEFINE_FINAL_TYPE(LfFactionTable, lf_faction_table, G_TYPE_OBJECT)

enum {
	SIGNAL_POLITICS,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
entry_free(gpointer data)
{
	Entry *entry;

	entry = (Entry *)data;
	g_free(entry->data.name);
	if (entry->children != NULL)
		g_array_unref(entry->children);
	g_free(entry);
}

static Entry *
lookup(
	LfFactionTable *self,
	gint            id
){
	return (Entry *)g_hash_table_lookup(self->entries, GINT_TO_POINTER(id));
}

/* a gint array holds @value */
static gboolean
array_contains(
	GArray *array,
	gint    value
){
	guint i;

	for (i = 0; array != NULL && i < array->len; i++) {
		if (g_array_index(array, gint, i) == value)
			return TRUE;
	}
	return FALSE;
}

/*
 * load_entries:
 * Copies the file's factions, links the children and draws the ruler
 * seeds as FactionFile does (classic's random stream from its start,
 * one rand() << 16 | rand() and one random_range_inclusive(0, 50) + 20
 * per faction in file order).
 */
static void
load_entries(LfFactionTable *self)
{
	g_autoptr(LfRandom) classic = NULL;
	guint count;
	guint i;
	gint base;
	gint range;

	g_hash_table_remove_all(self->entries);
	g_hash_table_remove_all(self->names);
	g_array_set_size(self->order, 0);
	memset(self->legal, 0, sizeof(self->legal));
	self->politics_started = FALSE;
	self->politics_time = 0;
	if (self->file == NULL)
		return;

	base = lf_society_table_int(NULL, "guilds", "politics/ruler-bonus-base", 20);
	range = lf_society_table_int(NULL, "guilds", "politics/ruler-bonus-range", 50);
	classic = lf_random_new(0);
	lf_random_classic_seed(classic, 1u);
	count = lf_faction_file_get_count(self->file);
	for (i = 0; i < count; i++) {
		const LfFactionData *data;
		Entry *entry;
		guint32 high;

		data = lf_faction_file_get_faction(self->file, i);
		if (data == NULL || lookup(self, data->id) != NULL)
			continue;
		entry = g_new0(Entry, 1);
		entry->data = *data;
		entry->data.name = g_strdup(data->name);
		entry->file_index = (gint)i;
		high = (guint32)lf_random_classic_rand(classic) << 16;
		entry->ruler_name_seed = (guint32)lf_random_classic_rand(classic) | high;
		entry->ruler_power_bonus = lf_random_classic_range(classic, 0, range + 1) + base;
		g_hash_table_insert(self->entries, GINT_TO_POINTER(data->id), entry);
		g_array_append_val(self->order, data->id);
		if (data->name != NULL) {
			g_autofree gchar *folded = NULL;

			folded = g_utf8_casefold(data->name, -1);
			if (!g_hash_table_contains(self->names, folded))
				g_hash_table_insert(self->names, g_steal_pointer(&folded),
				                    GINT_TO_POINTER(data->id));
		}
	}

	/* children by the parent field, in file order */
	for (i = 0; i < self->order->len; i++) {
		gint id;
		Entry *entry;
		Entry *parent;

		id = g_array_index(self->order, gint, i);
		entry = lookup(self, id);
		parent = entry->data.parent != 0 ? lookup(self, entry->data.parent) : NULL;
		if (parent == NULL)
			continue;
		if (parent->children == NULL)
			parent->children = g_array_new(FALSE, FALSE, sizeof(gint));
		g_array_append_val(parent->children, id);
	}
}

static void
lf_faction_table_dispose(GObject *object)
{
	LfFactionTable *self;

	self = LF_FACTION_TABLE(object);
	g_clear_object(&self->file);
	g_clear_object(&self->hooks);
	G_OBJECT_CLASS(lf_faction_table_parent_class)->dispose(object);
}

static void
lf_faction_table_finalize(GObject *object)
{
	LfFactionTable *self;

	self = LF_FACTION_TABLE(object);
	g_weak_ref_clear(&self->player);
	g_hash_table_unref(self->entries);
	g_hash_table_unref(self->names);
	g_array_unref(self->order);
	g_array_unref(self->questors);
	g_array_unref(self->excluded);
	G_OBJECT_CLASS(lf_faction_table_parent_class)->finalize(object);
}

static void
lf_faction_table_class_init(LfFactionTableClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_faction_table_dispose;
	object_class->finalize = lf_faction_table_finalize;

	signals[SIGNAL_POLITICS] = g_signal_new("politics", G_TYPE_FROM_CLASS(klass),
	                                        G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                        G_TYPE_NONE, 3, G_TYPE_STRING, G_TYPE_INT,
	                                        G_TYPE_INT);
}

static void
lf_faction_table_init(LfFactionTable *self)
{
	gint questor_ids[] = { 63, 851, 804, 807, 240, 846 };
	g_autoptr(GVariant) services = NULL;
	guint i;

	self->entries = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, entry_free);
	self->names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->order = g_array_new(FALSE, FALSE, sizeof(gint));
	g_weak_ref_init(&self->player, NULL);

	self->dark_brotherhood = lf_society_table_int(NULL, "guilds",
	                                              "faction-ids/dark-brotherhood", 108);
	self->generic_temple = lf_society_table_int(NULL, "guilds", "faction-ids/generic-temple",
	                                            450);
	self->generic_knightly_order = lf_society_table_int(NULL, "guilds",
	                                                    "faction-ids/generic-knightly-order",
	                                                    844);
	self->excluded = lf_society_table_ints(NULL, "guilds", "politics/excluded");

	/* the questor factions: the NPC services offering quests */
	self->questors = g_array_new(FALSE, FALSE, sizeof(gint));
	services = lf_society_table_node(NULL, "guilds", "npc-services");
	if (services != NULL && g_variant_is_of_type(services, G_VARIANT_TYPE_VARDICT)) {
		GVariantIter iter;
		const gchar *key;
		GVariant *value;

		g_variant_iter_init(&iter, services);
		while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
			const gchar *service;

			service = lf_society_variant_string(value, "service");
			if (service != NULL && strcmp(service, "quests") == 0) {
				gint id;

				id = (gint)g_ascii_strtoll(key, NULL, 10);
				g_array_append_val(self->questors, id);
			}
			g_variant_unref(value);
		}
	}
	if (self->questors->len == 0) {
		for (i = 0; i < G_N_ELEMENTS(questor_ids); i++)
			g_array_append_val(self->questors, questor_ids[i]);
	}
}

LfFactionTable *
lf_faction_table_new(
	LfFactionFile *factions,
	LfHookBus     *hooks
){
	LfFactionTable *self;

	g_return_val_if_fail(factions == NULL || LF_IS_FACTION_FILE(factions), NULL);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfFactionTable *)g_object_new(LF_TYPE_FACTION_TABLE, NULL);
	if (factions != NULL)
		self->file = (LfFactionFile *)g_object_ref(factions);
	if (hooks != NULL)
		self->hooks = (LfHookBus *)g_object_ref(hooks);
	load_entries(self);
	return self;
}

/* reads FACTION.TXT (real: the reader exists since M4) */
LfFactionTable *
lf_faction_table_new_from_vfs(
	LfVfs      *vfs,
	LfHookBus  *hooks,
	GError    **error
){
	g_autofree gchar *path = NULL;
	g_autoptr(LfFactionFile) file = NULL;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	path = lf_vfs_find_arena2(vfs, "FACTION.TXT");
	if (path == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "FACTION.TXT missing from %s",
		            lf_vfs_get_arena2_path(vfs));
		return NULL;
	}
	file = lf_faction_file_new_from_file(path, error);
	if (file == NULL)
		return NULL;
	return lf_faction_table_new(file, hooks);
}

guint
lf_faction_table_get_count(LfFactionTable *self)
{
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), 0);

	return self->order->len;
}

GArray *
lf_faction_table_get_ids(LfFactionTable *self)
{
	GArray *ids;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), NULL);

	ids = g_array_sized_new(FALSE, FALSE, sizeof(gint), self->order->len);
	g_array_append_vals(ids, self->order->data, self->order->len);
	return ids;
}

const LfFactionData *
lf_faction_table_get_faction(
	LfFactionTable *self,
	gint            id
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), NULL);

	entry = lookup(self, id);
	return entry != NULL ? &entry->data : NULL;
}

gint
lf_faction_table_find(
	LfFactionTable *self,
	const gchar    *name
){
	g_autofree gchar *folded = NULL;
	gpointer id;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), -1);

	if (name == NULL)
		return -1;
	folded = g_utf8_casefold(name, -1);
	if (!g_hash_table_lookup_extended(self->names, folded, NULL, &id))
		return -1;
	return GPOINTER_TO_INT(id);
}

const gchar *
lf_faction_table_get_name(
	LfFactionTable *self,
	gint            id
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), NULL);

	entry = lookup(self, id);
	return entry != NULL ? entry->data.name : NULL;
}

LfFactionType
lf_faction_table_get_faction_type(
	LfFactionTable *self,
	gint            id
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), LF_FACTION_TYPE_NONE);

	entry = lookup(self, id);
	if (entry == NULL || entry->data.type < (gint)LF_FACTION_TYPE_DAEDRA ||
	    entry->data.type > (gint)LF_FACTION_TYPE_PEOPLE)
		return LF_FACTION_TYPE_NONE;
	return (LfFactionType)entry->data.type;
}

LfGuildGroup
lf_faction_table_get_guild_group(
	LfFactionTable *self,
	gint            id
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), LF_GUILD_GROUP_NONE);

	entry = lookup(self, id);
	if (entry == NULL || entry->data.ggroup < (gint)LF_GUILD_GROUP_GGROUP0 ||
	    entry->data.ggroup > (gint)LF_GUILD_GROUP_ORSINIUM)
		return LF_GUILD_GROUP_NONE;
	return (LfGuildGroup)entry->data.ggroup;
}

gint
lf_faction_table_get_social_group(
	LfFactionTable *self,
	gint            id
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), -1);

	entry = lookup(self, id);
	return entry != NULL ? entry->data.sgroup : -1;
}

gint
lf_faction_table_get_parent(
	LfFactionTable *self,
	gint            id
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), 0);

	entry = lookup(self, id);
	return entry != NULL ? entry->data.parent : 0;
}

/*
 * lf_faction_table_get_region_faction:
 * GetRegionFaction: the province whose (0-based) region field is
 * @region; the first in file order when the data repeats one.
 */
gint
lf_faction_table_get_region_faction(
	LfFactionTable *self,
	gint            region
){
	guint i;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), -1);

	if (region < 0)
		return -1;
	for (i = 0; i < self->order->len; i++) {
		Entry *entry;

		entry = lookup(self, g_array_index(self->order, gint, i));
		if (entry->data.type == (gint)LF_FACTION_TYPE_PROVINCE && entry->data.region == region)
			return entry->data.id;
	}
	return -1;
}

gint
lf_faction_table_get_reputation(
	LfFactionTable *self,
	gint            id
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), 0);

	entry = lookup(self, id);
	return entry != NULL ? entry->data.rep : 0;
}

/* LF_HOOK_REPUTATION_CHANGED for one changed value */
static void
emit_changed(
	LfFactionTable *self,
	const gchar    *kind,
	gint            faction,
	gint            region,
	gint            previous,
	gint            value,
	const gchar    *reason
){
	g_autoptr(LfHookEvent) event = NULL;

	if (self->hooks == NULL || previous == value)
		return;
	event = lf_hook_event_new(LF_HOOK_REPUTATION_CHANGED);
	lf_hook_event_set_string(event, "kind", kind);
	if (faction != 0)
		lf_hook_event_set_int(event, "faction", faction);
	if (region >= 0)
		lf_hook_event_set_int(event, "region", region);
	lf_hook_event_set_int(event, "previous", previous);
	lf_hook_event_set_int(event, "reputation", value);
	lf_hook_event_set_int(event, "delta", value - previous);
	if (reason != NULL)
		lf_hook_event_set_string(event, "reason", reason);
	lf_hook_bus_emit(self->hooks, event);
}

/* sets one faction's reputation (clamped), emitting the hook */
static void
apply_reputation(
	LfFactionTable *self,
	Entry          *entry,
	gint            value,
	const gchar    *reason
){
	gint previous;

	previous = entry->data.rep;
	entry->data.rep = CLAMP(value, LF_REPUTATION_MIN, LF_REPUTATION_MAX);
	emit_changed(self, "faction", entry->data.id, -1, previous, entry->data.rep, reason);
}

gboolean
lf_faction_table_set_reputation(
	LfFactionTable *self,
	gint            id,
	gint            value,
	const gchar    *reason
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), FALSE);

	entry = lookup(self, id);
	if (entry == NULL)
		return FALSE;
	apply_reputation(self, entry, value, reason);
	return TRUE;
}

/* a single, non-propagating change; unknown ids (0 slots) do nothing */
static void
change_one(
	LfFactionTable *self,
	gint            id,
	gint            amount,
	const gchar    *reason
){
	Entry *entry;

	entry = lookup(self, id);
	if (entry != NULL)
		apply_reputation(self, entry, entry->data.rep + amount, reason);
}

static void change_propagated(LfFactionTable *self, gint id, gint amount, const gchar *reason,
                              guint depth);

/*
 * propagate_tree:
 * PropagateReputationChange: the full amount for the faction the change
 * started at, a root and the questor factions, half for every other
 * faction of the tree, then the children recursively.
 */
static void
propagate_tree(
	LfFactionTable *self,
	Entry          *node,
	gint            origin,
	gint            amount,
	const gchar    *reason
){
	gboolean full;
	guint i;

	full = node->data.id == origin || node->data.parent == 0 ||
	       array_contains(self->questors, node->data.id);
	change_one(self, node->data.id, full ? amount : amount / 2, reason);
	if (node->children == NULL)
		return;
	for (i = 0; i < node->children->len; i++) {
		Entry *child;

		child = lookup(self, g_array_index(node->children, gint, i));
		if (child != NULL)
			propagate_tree(self, child, origin, amount, reason);
	}
}

/*
 * change_propagated:
 * ChangeReputation(propagate: true), matched to classic: allies and
 * enemies first, then a knightly order's own and the generic order's
 * tree, or the faction's whole tree from its root (the Dark Brotherhood
 * counts as a root) and, under a god, the generic temple's.
 */
static void
change_propagated(
	LfFactionTable *self,
	gint            id,
	gint            amount,
	const gchar    *reason,
	guint           depth
){
	Entry *entry;
	Entry *root;
	gint allies[3];
	gint enemies[3];
	guint i;

	entry = lookup(self, id);
	if (entry == NULL)
		return;
	if (depth > PROPAGATE_DEPTH_MAX) {
		change_one(self, id, amount, reason);
		return;
	}

	allies[0] = entry->data.ally1;
	allies[1] = entry->data.ally2;
	allies[2] = entry->data.ally3;
	enemies[0] = entry->data.enemy1;
	enemies[1] = entry->data.enemy2;
	enemies[2] = entry->data.enemy3;
	for (i = 0; i < 3; i++) {
		change_one(self, allies[i], amount / 2, reason);
		change_one(self, enemies[i], -amount / 2, reason);
	}

	/* a knightly order: itself, then the generic order's hierarchy */
	if (entry->data.ggroup == (gint)LF_GUILD_GROUP_KNIGHTLY_ORDER &&
	    id != self->generic_knightly_order) {
		change_one(self, id, amount, reason);
		change_propagated(self, self->generic_knightly_order, amount, reason, depth + 1);
		return;
	}

	/* up to the root */
	root = entry;
	while (root->data.id != self->dark_brotherhood && root->data.parent != 0 &&
	       lookup(self, root->data.parent) != NULL)
		root = lookup(self, root->data.parent);
	if (root->children != NULL)
		propagate_tree(self, root, id, amount, reason);
	else
		change_one(self, id, amount, reason);

	/* a deity's tree also moves the generic temple's */
	if (root->data.type == (gint)LF_FACTION_TYPE_GOD && id != self->generic_temple)
		change_propagated(self, self->generic_temple, amount, reason, depth + 1);
}

gint
lf_faction_table_change_reputation(
	LfFactionTable *self,
	gint            id,
	gint            delta,
	gboolean        propagate,
	const gchar    *reason
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), 0);

	entry = lookup(self, id);
	if (entry == NULL)
		return 0;
	if (propagate)
		change_propagated(self, id, delta, reason, 0);
	else
		apply_reputation(self, entry, entry->data.rep + delta, reason);
	return entry->data.rep;
}

void
lf_faction_table_set_player(
	LfFactionTable *self,
	LfPlayer       *player
){
	g_return_if_fail(LF_IS_FACTION_TABLE(self));
	g_return_if_fail(player == NULL || LF_IS_PLAYER(player));

	g_weak_ref_set(&self->player, player);
}

/* the player's own social group standing (PlayerEntity.SGroupReputations) */
gint
lf_faction_table_get_social_reputation(
	LfFactionTable *self,
	gint            social_group
){
	g_autoptr(LfPlayer) player = NULL;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), 0);

	if (social_group < 0 || social_group >= LF_SOCIAL_GROUP_COUNT)
		return 0;
	player = (LfPlayer *)g_weak_ref_get(&self->player);
	if (player == NULL)
		return 0;
	return lf_player_get_reputation(player, (LfSocialGroup)social_group);
}

GArray *
lf_faction_table_get_children(
	LfFactionTable *self,
	gint            id
){
	GArray *children;
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), NULL);

	children = g_array_new(FALSE, FALSE, sizeof(gint));
	entry = lookup(self, id);
	if (entry != NULL && entry->children != NULL)
		g_array_append_vals(children, entry->children->data, entry->children->len);
	return children;
}

GArray *
lf_faction_table_find_factions(
	LfFactionTable *self,
	gint            type,
	gint            social_group,
	gint            guild_group,
	gint            region
){
	GArray *found;
	guint i;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), NULL);

	found = g_array_new(FALSE, FALSE, sizeof(gint));
	for (i = 0; i < self->order->len; i++) {
		Entry *entry;

		entry = lookup(self, g_array_index(self->order, gint, i));
		if ((type != -1 && entry->data.type != type) ||
		    (social_group != -1 && entry->data.sgroup != social_group) ||
		    (guild_group != -1 && entry->data.ggroup != guild_group) ||
		    (region != -1 && entry->data.region != region))
			continue;
		g_array_append_val(found, entry->data.id);
	}
	return found;
}

gint
lf_faction_table_find_by_type_and_region(
	LfFactionTable *self,
	gint            type,
	gint            region
){
	gint partial;
	guint i;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), -1);

	partial = -1;
	for (i = 0; i < self->order->len; i++) {
		Entry *entry;

		entry = lookup(self, g_array_index(self->order, gint, i));
		if (entry->data.type != type)
			continue;
		if (entry->data.region == region)
			return entry->data.id;
		if (entry->data.region == -1)
			partial = entry->data.id;
	}
	return partial;
}

gint
lf_faction_table_get_parent_group(
	LfFactionTable *self,
	gint            id
){
	Entry *entry;
	guint hops;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), 0);

	entry = lookup(self, id);
	if (entry == NULL)
		return 0;
	for (hops = 0; hops < 64; hops++) {
		Entry *parent;

		if (entry->data.parent == 0 || entry->data.type == (gint)LF_FACTION_TYPE_GROUP ||
		    entry->data.type == (gint)LF_FACTION_TYPE_PROVINCE ||
		    entry->data.type == (gint)LF_FACTION_TYPE_TEMPLE)
			break;
		parent = lookup(self, entry->data.parent);
		if (parent == NULL)
			break;
		entry = parent;
	}
	return entry->data.id;
}

gint
lf_faction_table_get_power(
	LfFactionTable *self,
	gint            id
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), 0);

	entry = lookup(self, id);
	return entry != NULL ? entry->data.power : 0;
}

gboolean
lf_faction_table_change_power(
	LfFactionTable *self,
	gint            id,
	gint            delta
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), FALSE);

	entry = lookup(self, id);
	if (entry == NULL)
		return FALSE;
	entry->data.power = CLAMP(entry->data.power + delta,
	                          lf_society_table_int(NULL, "guilds", "politics/power-min", 1),
	                          lf_society_table_int(NULL, "guilds", "politics/power-max", 100));
	return TRUE;
}

gboolean
lf_faction_table_get_flag(
	LfFactionTable *self,
	gint            id,
	gint            flag
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), FALSE);

	entry = lookup(self, id);
	return entry != NULL && (entry->data.flags & flag) != 0;
}

gboolean
lf_faction_table_set_flag(
	LfFactionTable *self,
	gint            id,
	gint            flag,
	gboolean        on
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), FALSE);

	entry = lookup(self, id);
	if (entry == NULL)
		return FALSE;
	if (on)
		entry->data.flags |= flag;
	else
		entry->data.flags &= ~flag;
	return TRUE;
}

gboolean
lf_faction_table_set_ruler(
	LfFactionTable *self,
	gint            id,
	gint            ruler
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), FALSE);

	entry = lookup(self, id);
	if (entry == NULL)
		return FALSE;
	entry->data.ruler = ruler;
	return TRUE;
}

gboolean
lf_faction_table_get_ruler_data(
	LfFactionTable *self,
	gint            id,
	gint           *power_bonus,
	guint32        *name_seed
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), FALSE);

	entry = lookup(self, id);
	if (entry == NULL)
		return FALSE;
	if (power_bonus != NULL)
		*power_bonus = entry->ruler_power_bonus;
	if (name_seed != NULL)
		*name_seed = entry->ruler_name_seed;
	return TRUE;
}

gboolean
lf_faction_table_is_ally(
	LfFactionTable *self,
	gint            id,
	gint            other
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), FALSE);

	entry = lookup(self, id);
	if (entry == NULL || lookup(self, other) == NULL)
		return FALSE;
	return entry->data.ally1 == other || entry->data.ally2 == other || entry->data.ally3 == other;
}

gboolean
lf_faction_table_is_enemy(
	LfFactionTable *self,
	gint            id,
	gint            other
){
	Entry *entry;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), FALSE);

	entry = lookup(self, id);
	if (entry == NULL || lookup(self, other) == NULL)
		return FALSE;
	return entry->data.enemy1 == other || entry->data.enemy2 == other ||
	       entry->data.enemy3 == other;
}

/* the slot @slot of three (ally or enemy fields) */
static gint *
relation_slot(
	gint *first,
	gint *second,
	gint *third,
	gint  slot
){
	switch (slot) {
	case 0:
		return first;
	case 1:
		return second;
	case 2:
		return third;
	default:
		return NULL;
	}
}

/* the first free one of three slots, NULL when full */
static gint *
free_slot(
	gint *first,
	gint *second,
	gint *third
){
	if (*first == 0)
		return first;
	if (*second == 0)
		return second;
	if (*third == 0)
		return third;
	return NULL;
}

gboolean
lf_faction_table_start_allies(
	LfFactionTable *self,
	gint            id,
	gint            slot,
	gint            other
){
	Entry *a;
	Entry *b;
	gint *target;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), FALSE);

	a = lookup(self, id);
	b = lookup(self, other);
	if (a == NULL || b == NULL)
		return FALSE;
	target = relation_slot(&a->data.ally1, &a->data.ally2, &a->data.ally3, slot);
	if (target != NULL)
		*target = other;
	target = free_slot(&b->data.ally1, &b->data.ally2, &b->data.ally3);
	if (target != NULL)
		*target = id;
	return TRUE;
}

/* clears every slot of the three holding @value */
static void
clear_slots(
	gint *first,
	gint *second,
	gint *third,
	gint  value
){
	if (*first == value)
		*first = 0;
	if (*second == value)
		*second = 0;
	if (*third == value)
		*third = 0;
}

gboolean
lf_faction_table_end_allies(
	LfFactionTable *self,
	gint            id,
	gint            other
){
	Entry *a;
	Entry *b;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), FALSE);

	a = lookup(self, id);
	b = lookup(self, other);
	if (a == NULL || b == NULL)
		return FALSE;
	clear_slots(&a->data.ally1, &a->data.ally2, &a->data.ally3, other);
	clear_slots(&b->data.ally1, &b->data.ally2, &b->data.ally3, id);
	return TRUE;
}

gboolean
lf_faction_table_start_enemies(
	LfFactionTable *self,
	gint            id,
	gint            slot,
	gint            other
){
	Entry *a;
	Entry *b;
	gint *target;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), FALSE);

	a = lookup(self, id);
	b = lookup(self, other);
	if (a == NULL || b == NULL)
		return FALSE;
	target = relation_slot(&a->data.enemy1, &a->data.enemy2, &a->data.enemy3, slot);
	if (target != NULL)
		*target = other;
	target = free_slot(&b->data.enemy1, &b->data.enemy2, &b->data.enemy3);
	if (target != NULL)
		*target = id;
	return TRUE;
}

gboolean
lf_faction_table_end_enemies(
	LfFactionTable *self,
	gint            id,
	gint            other
){
	Entry *a;
	Entry *b;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), FALSE);

	a = lookup(self, id);
	b = lookup(self, other);
	if (a == NULL || b == NULL)
		return FALSE;
	clear_slots(&a->data.enemy1, &a->data.enemy2, &a->data.enemy3, other);
	clear_slots(&b->data.enemy1, &b->data.enemy2, &b->data.enemy3, id);
	return TRUE;
}

/*
 * lf_faction_table_get_relation:
 * GetFaction2RelationToFaction1: walk @id's ancestors looking for
 * @other (1), @other's looking for @id (3), then compare the two roots
 * (2 when both have a parent and share the root).
 */
gint
lf_faction_table_get_relation(
	LfFactionTable *self,
	gint            id,
	gint            other
){
	Entry *a;
	Entry *b;
	guint hops;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), -1);

	a = lookup(self, id);
	b = lookup(self, other);
	if (a == NULL || b == NULL)
		return -1;
	if (id == other)
		return 0;
	for (hops = 0; a->data.parent != 0 && hops < 64; hops++) {
		Entry *parent;

		if (a->data.parent == other)
			return 1;
		parent = lookup(self, a->data.parent);
		if (parent == NULL)
			break;
		a = parent;
	}
	for (hops = 0; b->data.parent != 0 && hops < 64; hops++) {
		Entry *parent;

		if (b->data.parent == id)
			return 3;
		parent = lookup(self, b->data.parent);
		if (parent == NULL)
			break;
		b = parent;
	}
	if (a->data.id != id && b->data.id != other && a->data.id == b->data.id)
		return 2;
	return -1;
}

gboolean
lf_faction_table_is_related(
	LfFactionTable *self,
	gint            id,
	gint            other
){
	Entry *entry;
	guint hops;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), FALSE);

	for (hops = 0; hops < 64; hops++) {
		entry = lookup(self, id);
		if (entry == NULL)
			return FALSE;
		if (lf_faction_table_get_relation(self, id, other) > -1 ||
		    lf_faction_table_is_ally(self, id, other) || lf_faction_table_is_enemy(self, id, other))
			return TRUE;
		if (entry->data.parent == 0)
			return FALSE;
		id = entry->data.parent;
	}
	return FALSE;
}

gint
lf_faction_table_count_common_relations(
	LfFactionTable *self,
	gint            id,
	gint            other
){
	Entry *a;
	Entry *b;
	gint allies_a[3];
	gint allies_b[3];
	gint enemies_a[3];
	gint enemies_b[3];
	gint count;
	guint i;
	guint j;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), 0);

	a = lookup(self, id);
	b = lookup(self, other);
	if (a == NULL || b == NULL)
		return 0;
	allies_a[0] = a->data.ally1;
	allies_a[1] = a->data.ally2;
	allies_a[2] = a->data.ally3;
	allies_b[0] = b->data.ally1;
	allies_b[1] = b->data.ally2;
	allies_b[2] = b->data.ally3;
	enemies_a[0] = a->data.enemy1;
	enemies_a[1] = a->data.enemy2;
	enemies_a[2] = a->data.enemy3;
	enemies_b[0] = b->data.enemy1;
	enemies_b[1] = b->data.enemy2;
	enemies_b[2] = b->data.enemy3;

	/* DFU counts matching slots, empty (0) slots included */
	count = 0;
	for (i = 0; i < 3; i++) {
		for (j = 0; j < 3; j++) {
			if (allies_a[i] == allies_b[j])
				count++;
			if (enemies_a[i] == enemies_b[j])
				count++;
		}
	}
	return count;
}

/* --- politics --- */

/* isFactionValidForRumorMill: provinces, groups, subgroups minus the excluded */
static gboolean
takes_part(
	LfFactionTable *self,
	Entry          *entry
){
	if (entry == NULL)
		return FALSE;
	if (entry->data.type != (gint)LF_FACTION_TYPE_PROVINCE &&
	    entry->data.type != (gint)LF_FACTION_TYPE_GROUP &&
	    entry->data.type != (gint)LF_FACTION_TYPE_SUBGROUP)
		return FALSE;
	return !array_contains(self->excluded, entry->data.id);
}

/* the summed power of up to three related factions */
static gint
power_of(
	LfFactionTable *self,
	gint            first,
	gint            second,
	gint            third
){
	gint ids[3];
	gint sum;
	guint i;

	ids[0] = first;
	ids[1] = second;
	ids[2] = third;
	sum = 0;
	for (i = 0; i < 3; i++) {
		Entry *entry;

		entry = lookup(self, ids[i]);
		if (entry != NULL)
			sum += entry->data.power;
	}
	return sum;
}

/*
 * update_power:
 * One faction's weekly power roll: a failed d100 against parent / 10 +
 * allies / 10 + ruler bonus - enemies / 10 loses a point, else it gains
 * one; a child more powerful than the faction adds another.
 */
static void
update_power(
	LfFactionTable *self,
	Entry          *entry,
	LfRandom       *random
){
	Entry *parent;
	gint chance;
	guint i;

	parent = entry->data.parent != 0 ? lookup(self, entry->data.parent) : NULL;
	chance = (parent != NULL ? parent->data.power / 10 : 0) +
	         power_of(self, entry->data.ally1, entry->data.ally2, entry->data.ally3) / 10 +
	         entry->ruler_power_bonus -
	         power_of(self, entry->data.enemy1, entry->data.enemy2, entry->data.enemy3) / 10;
	lf_faction_table_change_power(self, entry->data.id,
	                              lf_random_success_roll(random, chance) ? 1 : -1);
	if (entry->children == NULL)
		return;
	for (i = 0; i < entry->children->len; i++) {
		Entry *child;

		child = lookup(self, g_array_index(entry->children, gint, i));
		if (child != NULL && child->data.power > entry->data.power) {
			lf_faction_table_change_power(self, entry->data.id, 1);
			break;
		}
	}
}

/* a random faction taking part in the politics, or NULL (DFU's draw) */
static Entry *
random_participant(
	LfFactionTable *self,
	LfRandom       *random
){
	g_autoptr(GArray) candidates = NULL;
	Entry *entry;

	candidates = g_array_sized_new(FALSE, FALSE, sizeof(gint), self->order->len);
	g_array_append_vals(candidates, self->order->data, self->order->len);
	entry = NULL;
	while (candidates->len > 0) {
		guint index;

		index = (guint)lf_random_range(random, 0, (gint)candidates->len);
		entry = lookup(self, g_array_index(candidates, gint, index));
		g_array_remove_index_fast(candidates, index);
		if (takes_part(self, entry))
			return entry;
	}
	return NULL;
}

/* none of the ally / enemy cross relations that forbid a new tie hold */
static gboolean
free_to_relate(
	LfFactionTable *self,
	Entry          *entry,
	gint            other
){
	return !lf_faction_table_is_ally(self, entry->data.id, other) &&
	       !lf_faction_table_is_enemy(self, entry->data.id, other) &&
	       !lf_faction_table_is_enemy(self, entry->data.ally1, other) &&
	       !lf_faction_table_is_enemy(self, entry->data.ally2, other) &&
	       !lf_faction_table_is_enemy(self, entry->data.ally3, other) &&
	       !lf_faction_table_is_ally(self, entry->data.enemy1, other) &&
	       !lf_faction_table_is_ally(self, entry->data.enemy2, other) &&
	       !lf_faction_table_is_ally(self, entry->data.enemy3, other);
}

static void
emit_politics(
	LfFactionTable *self,
	const gchar    *event,
	gint            faction,
	gint            other
){
	g_signal_emit(self, signals[SIGNAL_POLITICS], 0, event, faction, other);
}

/*
 * update_relations:
 * The 38-day conditions of RegionPowerAndConditionsUpdate without the
 * regional wars and calamities: alliances may end, rivalries (not
 * between bordering provinces at war) may end, a free ally slot may
 * take a new ally, a free enemy slot a new rival, and the ruler may
 * change (unless the faction is ruler-immune).
 */
static void
update_relations(
	LfFactionTable *self,
	Entry          *entry,
	LfRandom       *random
){
	gint immune_flag;
	gint power_sum;
	gint *allies[3];
	gint *enemies[3];
	guint i;

	immune_flag = lf_society_table_int(NULL, "guilds", "politics/ruler-immune-flag", 16);
	power_sum = entry->data.power / 5 + entry->ruler_power_bonus;
	allies[0] = &entry->data.ally1;
	allies[1] = &entry->data.ally2;
	allies[2] = &entry->data.ally3;
	enemies[0] = &entry->data.enemy1;
	enemies[1] = &entry->data.enemy2;
	enemies[2] = &entry->data.enemy3;

	/* alliances may end */
	for (i = 0; i < 3; i++) {
		gint ally;

		ally = *allies[i];
		if (ally == 0)
			continue;
		if (!lf_random_success_roll(random,
		        (power_sum + lf_faction_table_count_common_relations(self, entry->data.id, ally) * 3) /
		        5 + 70)) {
			lf_faction_table_end_allies(self, entry->data.id, ally);
			emit_politics(self, "alliance-ended", entry->data.id, ally);
		}
	}

	/* rivalries may end */
	for (i = 0; i < 3; i++) {
		gint enemy;

		enemy = *enemies[i];
		if (enemy == 0 || lookup(self, enemy) == NULL)
			continue;
		if (lf_random_success_roll(random,
		        (power_sum + lf_faction_table_count_common_relations(self, entry->data.id, enemy) * 3) /
		        5)) {
			lf_faction_table_end_enemies(self, entry->data.id, enemy);
			emit_politics(self, "rivalry-ended", entry->data.id, enemy);
		}
	}

	/* a free ally slot may take a new ally */
	for (i = 0; i < 3; i++) {
		Entry *other;

		if (*allies[i] != 0)
			continue;
		other = random_participant(self, random);
		if (other != NULL && other != entry && free_to_relate(self, entry, other->data.id) &&
		    lf_faction_table_get_relation(self, entry->data.id, other->data.id) == -1 &&
		    lf_random_success_roll(random,
		        (power_sum + lf_faction_table_count_common_relations(self, entry->data.id,
		                                                             other->data.id) * 3) / 5)) {
			lf_faction_table_start_allies(self, entry->data.id, (gint)i, other->data.id);
			emit_politics(self, "alliance-started", entry->data.id, other->data.id);
		}
		break;
	}

	/* a free enemy slot may take a new rival */
	for (i = 0; i < 3; i++) {
		Entry *other;
		gint relation;

		if (*enemies[i] != 0)
			continue;
		other = random_participant(self, random);
		if (other != NULL && other != entry && free_to_relate(self, entry, other->data.id)) {
			relation = lf_faction_table_get_relation(self, entry->data.id, other->data.id);
			if ((relation == -1 || relation == 2) &&
			    !lf_random_success_roll(random, (relation == 2 ? 10 : 0) +
			        (power_sum + lf_faction_table_count_common_relations(self, entry->data.id,
			                                                             other->data.id) * 3) /
			        5 + 70)) {
				lf_faction_table_start_enemies(self, entry->data.id, (gint)i, other->data.id);
				emit_politics(self, "rivalry-started", entry->data.id, other->data.id);
			}
		}
		break;
	}

	/* a new ruler: SetNewRulerData */
	if ((entry->data.flags & immune_flag) == 0 &&
	    !lf_random_success_roll(random, entry->ruler_power_bonus / 3 + 70)) {
		guint32 high;

		entry->ruler_power_bonus = lf_random_range_inclusive(random, 0, 50) + 20;
		high = lf_random_next_u32(random) << 16;
		entry->ruler_name_seed = (lf_random_next_u32(random) & 0xffffu) | high;
		emit_politics(self, "new-ruler", entry->data.id, 0);
	}
}

/* one pass over the participants in file order */
static void
run_politics(
	LfFactionTable *self,
	LfRandom       *random,
	gboolean        relations
){
	g_autoptr(GArray) ids = NULL;
	guint i;

	ids = lf_faction_table_get_ids(self);
	for (i = 0; i < ids->len; i++) {
		Entry *entry;

		entry = lookup(self, g_array_index(ids, gint, i));
		if (!takes_part(self, entry))
			continue;
		update_power(self, entry, random);
		if (relations)
			update_relations(self, entry, random);
	}
}

guint
lf_faction_table_advance(
	LfFactionTable *self,
	guint32         minutes,
	LfRandom       *random
){
	guint32 power_period;
	guint32 relations_period;
	guint32 from;
	guint32 boundary;
	guint handled;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), 0);
	g_return_val_if_fail(random == NULL || LF_IS_RANDOM(random), 0);

	if (!self->politics_started || minutes < self->politics_time) {
		self->politics_started = TRUE;
		self->politics_time = minutes;
		return 0;
	}
	power_period = (guint32)lf_society_table_int(NULL, "guilds", "politics/power-minutes", 10080);
	relations_period = (guint32)lf_society_table_int(NULL, "guilds",
	                                                 "politics/relations-minutes", 54720);
	if (power_period == 0)
		power_period = 10080u;
	if (relations_period == 0)
		relations_period = 54720u;

	/* every multiple of the power period in (from, minutes]; the
	 * relations run on the multiples of their own period among them
	 * as classic's minute loop does */
	from = self->politics_time;
	self->politics_time = minutes;
	handled = 0;
	boundary = (from / power_period + 1u) * power_period;
	while (boundary <= minutes && boundary > from) {
		if (random != NULL)
			run_politics(self, random, boundary % relations_period == 0);
		handled++;
		boundary += power_period;
	}
	return handled;
}

/* --- legal reputation store --- */

gint
lf_faction_table_get_legal_reputation(
	LfFactionTable *self,
	gint            region
){
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), 0);

	if (region < 0 || region >= LF_REGION_COUNT)
		return 0;
	return self->legal[region];
}

gint
lf_faction_table_change_legal_reputation(
	LfFactionTable *self,
	gint            region,
	gint            delta,
	const gchar    *reason
){
	gint previous;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), 0);

	if (region < 0 || region >= LF_REGION_COUNT)
		return 0;
	previous = self->legal[region];
	self->legal[region] = CLAMP(previous + delta, LF_REPUTATION_MIN, LF_REPUTATION_MAX);
	emit_changed(self, "legal", 0, region, previous, self->legal[region], reason);
	return self->legal[region];
}

/* --- reset and saves --- */

void
lf_faction_table_reset(LfFactionTable *self)
{
	g_return_if_fail(LF_IS_FACTION_TABLE(self));

	load_entries(self);
}

/* the politics fields of an entry differ from the file's */
static gboolean
politics_changed(
	LfFactionTable *self,
	Entry          *entry
){
	const LfFactionData *file;

	file = self->file != NULL ? lf_faction_file_lookup(self->file, entry->data.id) : NULL;
	if (file == NULL)
		return TRUE;
	return entry->data.power != file->power || entry->data.ruler != file->ruler ||
	       entry->data.ally1 != file->ally1 || entry->data.ally2 != file->ally2 ||
	       entry->data.ally3 != file->ally3 || entry->data.enemy1 != file->enemy1 ||
	       entry->data.enemy2 != file->enemy2 || entry->data.enemy3 != file->enemy3;
}

GVariant *
lf_faction_table_save_state(LfFactionTable *self)
{
	GVariantBuilder builder;
	GVariantBuilder factions;
	GVariantBuilder politics;
	GVariantBuilder legal;
	guint i;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), NULL);

	g_variant_builder_init(&factions, G_VARIANT_TYPE("a(iii)"));
	g_variant_builder_init(&politics, G_VARIANT_TYPE("a(iiiiiiiiiu)"));
	for (i = 0; i < self->order->len; i++) {
		const LfFactionData *file;
		Entry *entry;

		entry = lookup(self, g_array_index(self->order, gint, i));
		file = self->file != NULL ? lf_faction_file_lookup(self->file, entry->data.id) : NULL;
		if (file == NULL || file->rep != entry->data.rep || file->flags != entry->data.flags)
			g_variant_builder_add(&factions, "(iii)", entry->data.id, entry->data.rep,
			                      entry->data.flags);
		if (politics_changed(self, entry))
			g_variant_builder_add(&politics, "(iiiiiiiiiu)", entry->data.id, entry->data.power,
			                      entry->data.ruler, entry->data.ally1, entry->data.ally2,
			                      entry->data.ally3, entry->data.enemy1, entry->data.enemy2,
			                      entry->data.enemy3, entry->ruler_power_bonus,
			                      entry->ruler_name_seed);
	}
	g_variant_builder_init(&legal, G_VARIANT_TYPE("ai"));
	for (i = 0; i < LF_REGION_COUNT; i++)
		g_variant_builder_add(&legal, "i", self->legal[i]);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_uint32(LF_FACTION_TABLE_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "factions", g_variant_builder_end(&factions));
	g_variant_builder_add(&builder, "{sv}", "politics", g_variant_builder_end(&politics));
	g_variant_builder_add(&builder, "{sv}", "legal", g_variant_builder_end(&legal));
	g_variant_builder_add(&builder, "{sv}", "politics-time",
	                      g_variant_new_uint32(self->politics_started ? self->politics_time : 0u));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * lf_faction_table_restore_state:
 * Validates every member first (version, types), then resets and
 * applies; a bad state leaves the table reset.
 */
gboolean
lf_faction_table_restore_state(
	LfFactionTable  *self,
	GVariant        *state,
	GError         **error
){
	g_autoptr(GVariant) factions = NULL;
	g_autoptr(GVariant) politics = NULL;
	g_autoptr(GVariant) legal = NULL;
	GVariantIter iter;
	guint32 version;
	guint32 politics_time;
	gint id;
	gint rep;
	gint flags;
	gint values[8];
	gint bonus;
	guint32 seed;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	load_entries(self);
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "factions: state is not a{sv}");
		return FALSE;
	}
	if (!g_variant_lookup(state, "version", "u", &version)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "factions: no version");
		return FALSE;
	}
	if (version != LF_FACTION_TABLE_STATE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE,
		            "factions: state version %u, expected %u", version,
		            LF_FACTION_TABLE_STATE_VERSION);
		return FALSE;
	}
	factions = g_variant_lookup_value(state, "factions", NULL);
	politics = g_variant_lookup_value(state, "politics", NULL);
	legal = g_variant_lookup_value(state, "legal", NULL);
	if ((factions != NULL && !g_variant_is_of_type(factions, G_VARIANT_TYPE("a(iii)"))) ||
	    (politics != NULL && !g_variant_is_of_type(politics, G_VARIANT_TYPE("a(iiiiiiiiiu)"))) ||
	    (legal != NULL && !g_variant_is_of_type(legal, G_VARIANT_TYPE("ai")))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "factions: malformed state");
		return FALSE;
	}

	/* reputations and flags; ids the data lacks are skipped */
	if (factions != NULL) {
		g_variant_iter_init(&iter, factions);
		while (g_variant_iter_next(&iter, "(iii)", &id, &rep, &flags)) {
			Entry *entry;

			entry = lookup(self, id);
			if (entry == NULL)
				continue;
			entry->data.rep = CLAMP(rep, LF_REPUTATION_MIN, LF_REPUTATION_MAX);
			entry->data.flags = flags;
		}
	}
	if (politics != NULL) {
		g_variant_iter_init(&iter, politics);
		while (g_variant_iter_next(&iter, "(iiiiiiiiiu)", &id, &values[0], &values[1], &values[2],
		                           &values[3], &values[4], &values[5], &values[6], &values[7],
		                           &bonus, &seed)) {
			Entry *entry;

			entry = lookup(self, id);
			if (entry == NULL)
				continue;
			entry->data.power = values[0];
			entry->data.ruler = values[1];
			entry->data.ally1 = values[2];
			entry->data.ally2 = values[3];
			entry->data.ally3 = values[4];
			entry->data.enemy1 = values[5];
			entry->data.enemy2 = values[6];
			entry->data.enemy3 = values[7];
			entry->ruler_power_bonus = bonus;
			entry->ruler_name_seed = seed;
		}
	}
	if (legal != NULL) {
		gsize n;
		gsize i;
		const gint32 *raw;

		raw = (const gint32 *)g_variant_get_fixed_array(legal, &n, sizeof(gint32));
		for (i = 0; i < n && i < LF_REGION_COUNT; i++)
			self->legal[i] = CLAMP((gint)raw[i], LF_REPUTATION_MIN, LF_REPUTATION_MAX);
	}
	if (g_variant_lookup(state, "politics-time", "u", &politics_time) && politics_time != 0) {
		self->politics_started = TRUE;
		self->politics_time = politics_time;
	}
	return TRUE;
}
