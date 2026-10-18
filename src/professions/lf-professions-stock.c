/*
 * lf-professions-stock.c - the materials bag as a business's stock
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The M13 integration's seam between U13.1 (professions) and U13.5
 * (businesses): the "crafted" stock source (#LfStockSource) hands the
 * materials in the player's bag to the player's businesses at no cost,
 * their quality by tier.  Which materials a kind of business sells is
 * fixed here (crafted_kinds[]); a bank branch sells none.  See
 * docs/economy/business.org and docs/professions/professions.org.
 */

#include "librefall.h"
#include "professions/lf-professions-private.h"

struct _LfProfessionsStock {
	GObject        parent_instance;

	LfProfessions *professions;   /* weak pointer: the session owns it */
};

static void lf_professions_stock_iface_init(LfStockSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfProfessionsStock, lf_professions_stock, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_STOCK_SOURCE, lf_professions_stock_iface_init))

/* the material kinds (data/tables/professions.yaml) each business sells */
static const gchar * const *
crafted_kinds(LfBusinessKind kind)
{
	static const gchar * const shop[] = { "cloth", "leather", "hide", "gem", "fibre", "wood", "stone", NULL };
	static const gchar * const tavern[] = { "meal", "fish", "forage", NULL };
	static const gchar * const smithy[] = { "metal", NULL };
	static const gchar * const caravan[] = { "ore", "wood", "stone", "hide", "fibre", NULL };
	static const gchar * const alchemist[] = { "herb", "arcane", NULL };

	switch (kind) {
	case LF_BUSINESS_KIND_SHOP:
		return shop;
	case LF_BUSINESS_KIND_TAVERN:
		return tavern;
	case LF_BUSINESS_KIND_SMITHY:
		return smithy;
	case LF_BUSINESS_KIND_CARAVAN:
		return caravan;
	case LF_BUSINESS_KIND_ALCHEMIST:
		return alchemist;
	case LF_BUSINESS_KIND_BANK_BRANCH:
	default:
		return NULL;
	}
}

/* TRUE when the bag's @material is goods for @kind */
static gboolean
sells(
	LfProfessions  *professions,
	const gchar    *material,
	LfBusinessKind  kind
){
	const gchar * const *kinds;
	const LfPtMaterial *m;

	kinds = crafted_kinds(kind);
	m = lf_professions_table_find_material(lf_professions_get_table(professions), material);
	return kinds != NULL && m != NULL && m->kind != NULL && g_strv_contains(kinds, m->kind);
}

static const gchar *
stock_get_name(LfStockSource *self)
{
	(void)self;
	return LF_PROFESSIONS_STOCK_NAME;
}

/* every unit of every material the kind sells, at any tier */
static gint
stock_get_available(
	LfStockSource  *self,
	LfBusinessKind  kind
){
	LfProfessionsStock *stock;
	g_auto(GStrv) held = NULL;
	gint total;
	guint i;

	stock = LF_PROFESSIONS_STOCK(self);
	if (stock->professions == NULL)
		return 0;
	total = 0;
	held = lf_materials_bag_get_materials(lf_professions_get_bag(stock->professions));
	for (i = 0; held != NULL && held[i] != NULL; i++) {
		if (sells(stock->professions, held[i], kind))
			total += lf_materials_bag_get_total(lf_professions_get_bag(stock->professions), held[i]);
	}
	return total;
}

/*
 * Takes the units material by material (sorted ids, each the highest
 * tiers first, as lf_materials_bag_take() does); the quality is the
 * average of 45 + 10 per tier (common 55 .. artifact 105, clamped by
 * lf_stock_source_take() to 100); the player's own goods cost nothing.
 */
static gint
stock_take(
	LfStockSource  *self,
	LfBusinessKind  kind,
	gint            units,
	gint           *unit_cost,
	gint           *quality
){
	LfProfessionsStock *stock;
	LfMaterialsBag *bag;
	g_auto(GStrv) held = NULL;
	gint taken;
	gint tier_sum;
	guint i;

	stock = LF_PROFESSIONS_STOCK(self);
	*unit_cost = 0;
	*quality = 50;
	if (stock->professions == NULL)
		return 0;
	bag = lf_professions_get_bag(stock->professions);
	held = lf_materials_bag_get_materials(bag);
	taken = 0;
	tier_sum = 0;
	for (i = 0; held != NULL && held[i] != NULL && taken < units; i++) {
		gint have;
		gint n;
		gint sum;

		if (!sells(stock->professions, held[i], kind))
			continue;
		have = lf_materials_bag_get_total(bag, held[i]);
		n = MIN(have, units - taken);
		sum = 0;
		if (n > 0 && lf_materials_bag_take(bag, held[i], n, &sum)) {
			taken += n;
			tier_sum += sum;
		}
	}
	if (taken > 0)
		*quality = 45 + 10 * tier_sum / taken;
	return taken;
}

static void
lf_professions_stock_iface_init(LfStockSourceInterface *iface)
{
	iface->get_name = stock_get_name;
	iface->get_available = stock_get_available;
	iface->take = stock_take;
}

static void
lf_professions_stock_dispose(GObject *object)
{
	LfProfessionsStock *self;

	self = LF_PROFESSIONS_STOCK(object);
	if (self->professions != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->professions), (gpointer *)&self->professions);
		self->professions = NULL;
	}
	G_OBJECT_CLASS(lf_professions_stock_parent_class)->dispose(object);
}

static void
lf_professions_stock_class_init(LfProfessionsStockClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_professions_stock_dispose;
}

static void
lf_professions_stock_init(LfProfessionsStock *self)
{
	(void)self;
}

LfStockSource *
lf_professions_stock_new(LfProfessions *professions)
{
	LfProfessionsStock *self;

	g_return_val_if_fail(LF_IS_PROFESSIONS(professions), NULL);

	self = (LfProfessionsStock *)g_object_new(LF_TYPE_PROFESSIONS_STOCK, NULL);
	self->professions = professions;
	g_object_add_weak_pointer(G_OBJECT(professions), (gpointer *)&self->professions);
	return LF_STOCK_SOURCE(self);
}

void
lf_professions_stock_register(LfSession *session)
{
	LfProfessions *professions;
	LfEstate *estate;
	LfBusinesses *businesses;
	g_autoptr(LfStockSource) source = NULL;

	g_return_if_fail(LF_IS_SESSION(session));

	professions = lf_professions_get_for_session(session);
	estate = lf_estate_get_for_session(session);
	businesses = estate != NULL ? lf_estate_get_businesses(estate) : NULL;
	if (professions == NULL || businesses == NULL ||
	    lf_businesses_get_stock_source(businesses, LF_PROFESSIONS_STOCK_NAME) != NULL)
		return;
	source = lf_professions_stock_new(professions);
	(void)lf_businesses_add_stock_source(businesses, source);
}
