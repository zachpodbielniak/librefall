/*
 * lf-item-tooltips.c - the item tooltip service
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Providers live in an array in registration order; a build sorts a
 * snapshot by effective priority (the override, else the provider's
 * own), stably, so equal priorities keep the order sections were added.
 * The tooltip under construction is exposed through
 * lf_item_tooltips_get_building() for the whole build (sections, the
 * hook and the signal) so script functions can edit it.
 */

#include "librefall.h"
#include "tooltip/lf-item-tooltips-private.h"

#define TOOLTIPS_DATA_KEY "lf-item-tooltips"

/* --- the function section --- */

#define LF_TYPE_SECTION_PROVIDER (lf_section_provider_get_type())
G_DECLARE_FINAL_TYPE(LfSectionProvider, lf_section_provider, LF, SECTION_PROVIDER, GObject)

struct _LfSectionProvider {
	GObject               parent_instance;

	gchar                *id;
	gint                  priority;
	LfTooltipSectionFunc  func;
	gpointer              user_data;
	GDestroyNotify        notify;
};

static void lf_section_provider_iface_init(LfTooltipProviderInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfSectionProvider, lf_section_provider, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_TOOLTIP_PROVIDER, lf_section_provider_iface_init))

static void
lf_section_provider_finalize(GObject *object)
{
	LfSectionProvider *self;

	self = LF_SECTION_PROVIDER(object);
	if (self->notify != NULL)
		self->notify(self->user_data);
	g_free(self->id);
	G_OBJECT_CLASS(lf_section_provider_parent_class)->finalize(object);
}

static void
lf_section_provider_class_init(LfSectionProviderClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_section_provider_finalize;
}

static void
lf_section_provider_init(LfSectionProvider *self)
{
	(void)self;
}

static const gchar *
section_get_id(LfTooltipProvider *provider)
{
	return LF_SECTION_PROVIDER(provider)->id;
}

static gint
section_get_priority(LfTooltipProvider *provider)
{
	return LF_SECTION_PROVIDER(provider)->priority;
}

static void
section_add_lines(
	LfTooltipProvider *provider,
	LfTooltipContext  *context,
	LrgTooltip        *tooltip
){
	LfSectionProvider *self;

	self = LF_SECTION_PROVIDER(provider);
	if (self->func != NULL)
		self->func(context, tooltip, self->user_data);
}

static void
lf_section_provider_iface_init(LfTooltipProviderInterface *iface)
{
	iface->get_id = section_get_id;
	iface->get_priority = section_get_priority;
	iface->add_lines = section_add_lines;
}

LfTooltipProvider *
lf_section_provider_new(
	const gchar          *id,
	gint                  priority,
	LfTooltipSectionFunc  func,
	gpointer              user_data,
	GDestroyNotify        notify
){
	LfSectionProvider *self;

	self = (LfSectionProvider *)g_object_new(LF_TYPE_SECTION_PROVIDER, NULL);
	self->id = g_strdup(id);
	self->priority = priority;
	self->func = func;
	self->user_data = user_data;
	self->notify = notify;
	return LF_TOOLTIP_PROVIDER(self);
}

/* --- the service --- */

typedef struct {
	LfTooltipProvider *provider;   /* owned */
	gchar             *owner;
	guint              seq;
} Entry;

struct _LfItemTooltips {
	GObject           parent_instance;

	GArray           *entries;       /* Entry */
	guint             next_seq;
	GHashTable       *hidden;        /* id -> TRUE */
	GHashTable       *priorities;    /* id -> GINT_TO_POINTER(priority + offset) */
	GHashTable       *compare_held;  /* source -> TRUE */
	LfHookBus        *hooks;         /* owned, nullable */
	LrgTooltip       *building;      /* borrowed */
	LfTooltipContext *building_ctx;  /* borrowed */
};

enum {
	SIGNAL_BUILT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* the service building a tooltip now (script functions find it here) */
static LfItemTooltips *current_service;

G_DEFINE_FINAL_TYPE(LfItemTooltips, lf_item_tooltips, G_TYPE_OBJECT)

/* priorities are stored shifted so that 0 never reads as "unset" */
#define PRIORITY_BIAS (1 << 30)

static void
entry_clear(gpointer data)
{
	Entry *entry;

	entry = (Entry *)data;
	g_clear_object(&entry->provider);
	g_free(entry->owner);
}

static void
lf_item_tooltips_dispose(GObject *object)
{
	LfItemTooltips *self;

	self = LF_ITEM_TOOLTIPS(object);
	g_clear_object(&self->hooks);
	G_OBJECT_CLASS(lf_item_tooltips_parent_class)->dispose(object);
}

static void
lf_item_tooltips_finalize(GObject *object)
{
	LfItemTooltips *self;

	self = LF_ITEM_TOOLTIPS(object);
	g_array_unref(self->entries);
	g_hash_table_unref(self->hidden);
	g_hash_table_unref(self->priorities);
	g_hash_table_unref(self->compare_held);
	G_OBJECT_CLASS(lf_item_tooltips_parent_class)->finalize(object);
}

static void
lf_item_tooltips_class_init(LfItemTooltipsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_item_tooltips_dispose;
	object_class->finalize = lf_item_tooltips_finalize;

	/* LfItemTooltips::built (documented in the header): the context and the finished tooltip */
	signals[SIGNAL_BUILT] = g_signal_new("built", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
		NULL, NULL, NULL, G_TYPE_NONE, 2, LF_TYPE_TOOLTIP_CONTEXT, LRG_TYPE_TOOLTIP);
}

static void
lf_item_tooltips_init(LfItemTooltips *self)
{
	self->entries = g_array_new(FALSE, TRUE, sizeof(Entry));
	g_array_set_clear_func(self->entries, entry_clear);
	self->hidden = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->priorities = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->compare_held = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

LfItemTooltips *
lf_item_tooltips_new(void)
{
	LfItemTooltips *self;

	self = (LfItemTooltips *)g_object_new(LF_TYPE_ITEM_TOOLTIPS, NULL);
	lf_item_tooltips_register_builtin(self);
	return self;
}

LfItemTooltips *
lf_item_tooltips_attach(LfSession *session)
{
	LfItemTooltips *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_item_tooltips_get_for_session(session);
	if (self != NULL)
		return self;
	self = lf_item_tooltips_new();
	if (lf_session_get_hooks(session) != NULL)
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
	g_object_set_data_full(G_OBJECT(session), TOOLTIPS_DATA_KEY, self, g_object_unref);
	return self;
}

LfItemTooltips *
lf_item_tooltips_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfItemTooltips *)g_object_get_data(G_OBJECT(session), TOOLTIPS_DATA_KEY);
}

void
lf_item_tooltips_set_hooks(
	LfItemTooltips *self,
	LfHookBus      *hooks
){
	g_return_if_fail(LF_IS_ITEM_TOOLTIPS(self));
	g_set_object(&self->hooks, hooks);
}

/* --- providers --- */

static gint
find_entry(
	LfItemTooltips *self,
	const gchar    *id
){
	guint i;

	for (i = 0; i < self->entries->len; i++) {
		Entry *entry;

		entry = &g_array_index(self->entries, Entry, i);
		if (g_strcmp0(lf_tooltip_provider_get_id(entry->provider), id) == 0)
			return (gint)i;
	}
	return -1;
}

gboolean
lf_item_tooltips_add_provider(
	LfItemTooltips    *self,
	LfTooltipProvider *provider,
	const gchar       *owner,
	GError           **error
){
	Entry entry;
	const gchar *id;

	g_return_val_if_fail(LF_IS_ITEM_TOOLTIPS(self), FALSE);
	g_return_val_if_fail(LF_IS_TOOLTIP_PROVIDER(provider), FALSE);

	id = lf_tooltip_provider_get_id(provider);
	if (id == NULL || id[0] == '\0') {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "a tooltip section needs an id");
		return FALSE;
	}
	if (find_entry(self, id) >= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "a tooltip section '%s' exists already", id);
		return FALSE;
	}
	entry.provider = (LfTooltipProvider *)g_object_ref(provider);
	entry.owner = g_strdup(owner);
	entry.seq = self->next_seq++;
	g_array_append_val(self->entries, entry);
	return TRUE;
}

gboolean
lf_item_tooltips_add_section(
	LfItemTooltips       *self,
	const gchar          *id,
	gint                  priority,
	const gchar          *owner,
	LfTooltipSectionFunc  func,
	gpointer              user_data,
	GDestroyNotify        notify,
	GError              **error
){
	g_autoptr(LfTooltipProvider) provider = NULL;

	g_return_val_if_fail(LF_IS_ITEM_TOOLTIPS(self), FALSE);

	if (func == NULL) {
		/* nothing to run: free what the caller handed over */
		if (notify != NULL)
			notify(user_data);
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "a tooltip section needs a function");
		return FALSE;
	}
	provider = lf_section_provider_new(id != NULL ? id : "", priority, func, user_data, notify);
	return lf_item_tooltips_add_provider(self, provider, owner, error);
}

gboolean
lf_item_tooltips_remove_provider(
	LfItemTooltips *self,
	const gchar    *id
){
	gint index;

	g_return_val_if_fail(LF_IS_ITEM_TOOLTIPS(self), FALSE);

	index = id != NULL ? find_entry(self, id) : -1;
	if (index < 0)
		return FALSE;
	g_array_remove_index(self->entries, (guint)index);
	return TRUE;
}

guint
lf_item_tooltips_remove_owner(
	LfItemTooltips *self,
	const gchar    *owner
){
	guint removed;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM_TOOLTIPS(self), 0);

	removed = 0;
	if (owner == NULL)
		return 0;
	for (i = self->entries->len; i > 0; i--) {
		Entry *entry;

		entry = &g_array_index(self->entries, Entry, i - 1);
		if (g_strcmp0(entry->owner, owner) == 0) {
			g_array_remove_index(self->entries, i - 1);
			removed++;
		}
	}
	return removed;
}

/* the effective priority of an entry */
static gint
effective_priority(
	LfItemTooltips *self,
	const Entry    *entry
){
	gpointer value;
	const gchar *id;

	id = lf_tooltip_provider_get_id(entry->provider);
	if (g_hash_table_lookup_extended(self->priorities, id, NULL, &value))
		return GPOINTER_TO_INT(value) - PRIORITY_BIAS;
	return lf_tooltip_provider_get_priority(entry->provider);
}

/* a stable sorted snapshot of the entries (Entry *, borrowed) */
static GPtrArray *
sorted_entries(LfItemTooltips *self)
{
	GPtrArray *list;
	guint i;
	guint j;

	list = g_ptr_array_new();
	for (i = 0; i < self->entries->len; i++) {
		Entry *entry;
		gint prio;

		entry = &g_array_index(self->entries, Entry, i);
		prio = effective_priority(self, entry);
		/* insertion sort: stable, and the lists are a dozen long */
		for (j = list->len; j > 0; j--) {
			Entry *before;

			before = (Entry *)g_ptr_array_index(list, j - 1);
			if (effective_priority(self, before) <= prio)
				break;
		}
		g_ptr_array_insert(list, (gint)j, entry);
	}
	return list;
}

gchar **
lf_item_tooltips_get_provider_ids(LfItemTooltips *self)
{
	g_autoptr(GPtrArray) list = NULL;
	GPtrArray *ids;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM_TOOLTIPS(self), NULL);

	list = sorted_entries(self);
	ids = g_ptr_array_new();
	for (i = 0; i < list->len; i++)
		g_ptr_array_add(ids, g_strdup(lf_tooltip_provider_get_id(((Entry *)g_ptr_array_index(list, i))->provider)));
	g_ptr_array_add(ids, NULL);
	return (gchar **)g_ptr_array_free(ids, FALSE);
}

gboolean
lf_item_tooltips_set_hidden(
	LfItemTooltips *self,
	const gchar    *id,
	gboolean        hidden
){
	g_return_val_if_fail(LF_IS_ITEM_TOOLTIPS(self), FALSE);

	if (id == NULL || id[0] == '\0')
		return FALSE;
	if (hidden)
		g_hash_table_insert(self->hidden, g_strdup(id), GINT_TO_POINTER(1));
	else
		g_hash_table_remove(self->hidden, id);
	return TRUE;
}

gboolean
lf_item_tooltips_is_hidden(
	LfItemTooltips *self,
	const gchar    *id
){
	g_return_val_if_fail(LF_IS_ITEM_TOOLTIPS(self), FALSE);

	return id != NULL && g_hash_table_contains(self->hidden, id);
}

gboolean
lf_item_tooltips_set_priority(
	LfItemTooltips *self,
	const gchar    *id,
	gint            priority
){
	g_return_val_if_fail(LF_IS_ITEM_TOOLTIPS(self), FALSE);

	if (id == NULL || id[0] == '\0')
		return FALSE;
	g_hash_table_insert(self->priorities, g_strdup(id),
	                    GINT_TO_POINTER(CLAMP(priority, -PRIORITY_BIAS / 2, PRIORITY_BIAS / 2) + PRIORITY_BIAS));
	return TRUE;
}

void
lf_item_tooltips_reset_sections(LfItemTooltips *self)
{
	g_return_if_fail(LF_IS_ITEM_TOOLTIPS(self));

	g_hash_table_remove_all(self->hidden);
	g_hash_table_remove_all(self->priorities);
}

/* --- building --- */

LrgTooltip *
lf_item_tooltips_build(
	LfItemTooltips    *self,
	LfTooltipContext  *context,
	GError           **error
){
	g_autoptr(GPtrArray) list = NULL;
	g_autoptr(LrgTooltip) tooltip = NULL;
	LfItem *item;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM_TOOLTIPS(self), NULL);
	g_return_val_if_fail(LF_IS_TOOLTIP_CONTEXT(context), NULL);

	if (self->building != NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_FAILED,
		                    "a tooltip is being built: sections must not build another");
		return NULL;
	}
	item = lf_tooltip_context_get_item(context);
	tooltip = lrg_tooltip_new();
	self->building = tooltip;
	self->building_ctx = context;
	g_object_ref(self);
	current_service = self;

	/* the sections, in priority order, hidden ones skipped */
	list = sorted_entries(self);
	g_ptr_array_ref(list);
	for (i = 0; i < list->len; i++) {
		g_autoptr(LfTooltipProvider) provider = NULL;
		const gchar *id;
		guint before;
		guint after;
		guint k;

		provider = (LfTooltipProvider *)g_object_ref(((Entry *)g_ptr_array_index(list, i))->provider);
		id = lf_tooltip_provider_get_id(provider);
		if (g_hash_table_contains(self->hidden, id))
			continue;
		before = lrg_tooltip_get_n_lines(tooltip);
		lf_tooltip_provider_add_lines(provider, context, tooltip);
		after = lrg_tooltip_get_n_lines(tooltip);
		/* a line without an id is named after its section so scripts can anchor on it */
		for (k = before; k < after; k++) {
			LrgTooltipLine *line;

			line = lrg_tooltip_get_line(tooltip, k);
			if (line != NULL && (lrg_tooltip_line_get_id(line) == NULL ||
			                     lrg_tooltip_line_get_id(line)[0] == '\0'))
				lrg_tooltip_line_set_id(line, id);
		}
	}
	g_ptr_array_unref(list);

	/* OnTooltipSetItem: the hook, then the signal */
	if (self->hooks != NULL && lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_ITEM_TOOLTIP) > 0) {
		g_autoptr(LfHookEvent) event = NULL;
		g_autofree gchar *name = NULL;
		const gchar *nick;

		event = lf_hook_event_new(LF_HOOK_ITEM_TOOLTIP);
		lf_hook_event_set_int(event, "item", (gint64)lf_item_get_uid(item));
		name = lf_item_get_name(item);
		lf_hook_event_set_string(event, "name", name);
		nick = lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)lf_item_get_tier(item));
		lf_hook_event_set_string(event, "tier", nick != NULL ? nick : "none");
		nick = lf_enum_to_nick(LF_TYPE_ITEM_GROUP, (gint)lf_item_get_group(item));
		lf_hook_event_set_string(event, "group", nick != NULL ? nick : "none");
		nick = lf_enum_to_nick(LF_TYPE_TOOLTIP_SOURCE, (gint)lf_tooltip_context_get_source(context));
		lf_hook_event_set_string(event, "source", nick != NULL ? nick : "other");
		lf_hook_event_set_boolean(event, "comparison", lf_tooltip_context_get_comparison(context));
		lf_hook_event_set_boolean(event, "compared", lf_tooltip_context_get_compare_item(context) != NULL);
		lf_hook_event_set_int(event, "value", (gint64)lf_item_get_value(item));
		lf_hook_event_set_double(event, "weight", lf_item_get_weight(item));
		lf_hook_event_set_int(event, "stack", (gint64)lf_item_get_stack_count(item));
		nick = lf_enum_to_nick(LF_TYPE_EQUIP_SLOT, (gint)lf_item_get_equip_slot(item));
		lf_hook_event_set_string(event, "equip-slot", nick != NULL ? nick : "none");
		lf_hook_event_set_boolean(event, "identified", lf_item_is_identified(item));
		lf_hook_event_set_int(event, "lines", (gint64)lrg_tooltip_get_n_lines(tooltip));
		lf_hook_bus_emit(self->hooks, event);
	}
	g_signal_emit(self, signals[SIGNAL_BUILT], 0, context, tooltip);

	self->building = NULL;
	self->building_ctx = NULL;
	current_service = NULL;
	g_object_unref(self);
	return (LrgTooltip *)g_steal_pointer(&tooltip);
}

LfItemTooltips *
lf_item_tooltips_get_current(void)
{
	return current_service;
}

LrgTooltip *
lf_item_tooltips_get_building(LfItemTooltips *self)
{
	g_return_val_if_fail(LF_IS_ITEM_TOOLTIPS(self), NULL);
	return self->building;
}

LfTooltipContext *
lf_item_tooltips_get_building_context(LfItemTooltips *self)
{
	g_return_val_if_fail(LF_IS_ITEM_TOOLTIPS(self), NULL);
	return self->building_ctx;
}

/* --- the compare modifier --- */

void
lf_item_tooltips_set_compare_held(
	LfItemTooltips *self,
	const gchar    *source,
	gboolean        held
){
	g_return_if_fail(LF_IS_ITEM_TOOLTIPS(self));
	g_return_if_fail(source != NULL);

	if (held)
		g_hash_table_insert(self->compare_held, g_strdup(source), GINT_TO_POINTER(1));
	else
		g_hash_table_remove(self->compare_held, source);
}

gboolean
lf_item_tooltips_get_compare_held(LfItemTooltips *self)
{
	g_return_val_if_fail(LF_IS_ITEM_TOOLTIPS(self), FALSE);
	return g_hash_table_size(self->compare_held) > 0;
}

/* --- what an item would replace --- */

/* the other slot of a pair, NONE for a single slot */
static LfEquipSlot
sibling_slot(LfEquipSlot slot)
{
	switch (slot) {
	case LF_EQUIP_SLOT_AMULET0: return LF_EQUIP_SLOT_AMULET1;
	case LF_EQUIP_SLOT_AMULET1: return LF_EQUIP_SLOT_AMULET0;
	case LF_EQUIP_SLOT_BRACELET0: return LF_EQUIP_SLOT_BRACELET1;
	case LF_EQUIP_SLOT_BRACELET1: return LF_EQUIP_SLOT_BRACELET0;
	case LF_EQUIP_SLOT_RING0: return LF_EQUIP_SLOT_RING1;
	case LF_EQUIP_SLOT_RING1: return LF_EQUIP_SLOT_RING0;
	case LF_EQUIP_SLOT_BRACER0: return LF_EQUIP_SLOT_BRACER1;
	case LF_EQUIP_SLOT_BRACER1: return LF_EQUIP_SLOT_BRACER0;
	case LF_EQUIP_SLOT_MARK0: return LF_EQUIP_SLOT_MARK1;
	case LF_EQUIP_SLOT_MARK1: return LF_EQUIP_SLOT_MARK0;
	case LF_EQUIP_SLOT_CRYSTAL0: return LF_EQUIP_SLOT_CRYSTAL1;
	case LF_EQUIP_SLOT_CRYSTAL1: return LF_EQUIP_SLOT_CRYSTAL0;
	default: return LF_EQUIP_SLOT_NONE;
	}
}

/* appends the item worn in @slot unless it is @item or already listed */
static void
add_worn(
	GPtrArray    *out,
	LfEquipTable *equip,
	LfEquipSlot   slot,
	LfItem       *item
){
	LfItem *worn;

	if (slot == LF_EQUIP_SLOT_NONE)
		return;
	worn = lf_equip_table_get_item(equip, slot);
	if (worn == NULL || worn == item)
		return;
	if (!g_ptr_array_find(out, worn, NULL))
		g_ptr_array_add(out, g_object_ref(worn));
}

GPtrArray *
lf_item_tooltips_get_equipped_for(
	LfSession *session,
	LfItem    *item
){
	GPtrArray *out;
	LfPlayer *player;
	LfEquipTable *equip;
	LfEquipSlot slot;

	g_return_val_if_fail(LF_IS_ITEM(item), NULL);

	out = g_ptr_array_new_with_free_func(g_object_unref);
	player = session != NULL ? lf_session_get_player(session) : NULL;
	equip = player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL;
	slot = lf_item_get_equip_slot(item);
	if (equip == NULL || slot == LF_EQUIP_SLOT_NONE)
		return out;
	add_worn(out, equip, slot, item);
	add_worn(out, equip, sibling_slot(slot), item);
	/* a two-handed weapon also pushes the off hand out */
	if (lf_item_is_two_handed(item))
		add_worn(out, equip, LF_EQUIP_SLOT_LEFT_HAND, item);
	return out;
}
