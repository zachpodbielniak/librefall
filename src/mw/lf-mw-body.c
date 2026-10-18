/*
 * lf-mw-body.c - assembling a Morrowind body
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Written from the record layouts (RACE, BODY, ARMO, CLOT) and the
 * slot list of the public format descriptions; how the game picks and
 * layers parts is re-derived from what it shows (skin, then clothing,
 * then armour; helmets hide hair; beast races go barefoot).
 */

#include "librefall.h"

#include <string.h>

typedef struct {
	gchar            *body_id;
	gchar            *model;
	gchar            *item;
	LfMwBodyPartKind  kind;
} Slot;

struct _LfMwBodyPlan {
	gint      ref_count;
	gchar    *race;
	gboolean  female;
	gboolean  first_person;
	Slot      slots[LF_MW_PART_SLOT_COUNT];
};

G_DEFINE_BOXED_TYPE(LfMwBodyPlan, lf_mw_body_plan, lf_mw_body_plan_ref, lf_mw_body_plan_unref)

/* --- mappings --- */

const gchar *
lf_mw_race_id_for_daggerfall(LfRace race)
{
	switch (race) {
	case LF_RACE_BRETON:
		return "Breton";
	case LF_RACE_REDGUARD:
		return "Redguard";
	case LF_RACE_NORD:
		return "Nord";
	case LF_RACE_DARK_ELF:
		return "Dark Elf";
	case LF_RACE_HIGH_ELF:
		return "High Elf";
	case LF_RACE_WOOD_ELF:
		return "Wood Elf";
	case LF_RACE_KHAJIIT:
		return "Khajiit";
	case LF_RACE_ARGONIAN:
		return "Argonian";
	case LF_RACE_NONE:
	default:
		return NULL;
	}
}

static const gchar *const attach_nodes[LF_MW_PART_SLOT_COUNT] = {
	"Head",            /* head */
	"Head",            /* hair */
	"Neck",
	"Chest",           /* cuirass */
	"Groin",
	"Groin",           /* skirt */
	"Right Hand",
	"Left Hand",
	"Right Wrist",
	"Left Wrist",
	"Shield Bone",
	"Right Forearm",
	"Left Forearm",
	"Right Upper Arm",
	"Left Upper Arm",
	"Right Foot",
	"Left Foot",
	"Right Ankle",
	"Left Ankle",
	"Right Knee",
	"Left Knee",
	"Right Upper Leg",
	"Left Upper Leg",
	"Right Clavicle",  /* right pauldron */
	"Left Clavicle",   /* left pauldron */
	"Weapon Bone",
	"Tail"
};

const gchar *
lf_mw_part_slot_get_attach_node(LfMwPartSlot slot)
{
	if ((guint)slot >= LF_MW_PART_SLOT_COUNT)
		return "Bip01";
	return attach_nodes[slot];
}

gboolean
lf_mw_part_slot_is_left(LfMwPartSlot slot)
{
	switch (slot) {
	case LF_MW_PART_SLOT_LEFT_HAND:
	case LF_MW_PART_SLOT_LEFT_WRIST:
	case LF_MW_PART_SLOT_LEFT_FOREARM:
	case LF_MW_PART_SLOT_LEFT_UPPER_ARM:
	case LF_MW_PART_SLOT_LEFT_FOOT:
	case LF_MW_PART_SLOT_LEFT_ANKLE:
	case LF_MW_PART_SLOT_LEFT_KNEE:
	case LF_MW_PART_SLOT_LEFT_UPPER_LEG:
	case LF_MW_PART_SLOT_LEFT_PAULDRON:
		return TRUE;
	default:
		return FALSE;
	}
}

gboolean
lf_mw_part_slot_is_first_person(LfMwPartSlot slot)
{
	switch (slot) {
	case LF_MW_PART_SLOT_RIGHT_HAND:
	case LF_MW_PART_SLOT_LEFT_HAND:
	case LF_MW_PART_SLOT_RIGHT_WRIST:
	case LF_MW_PART_SLOT_LEFT_WRIST:
	case LF_MW_PART_SLOT_RIGHT_FOREARM:
	case LF_MW_PART_SLOT_LEFT_FOREARM:
	case LF_MW_PART_SLOT_RIGHT_UPPER_ARM:
	case LF_MW_PART_SLOT_LEFT_UPPER_ARM:
	case LF_MW_PART_SLOT_SHIELD:
	case LF_MW_PART_SLOT_WEAPON:
		return TRUE;
	default:
		return FALSE;
	}
}

guint
lf_mw_body_part_index_get_slots(
	LfMwBodyPartIndex  index,
	LfMwPartSlot      *out_slots
){
	g_return_val_if_fail(out_slots != NULL, 0);

	switch (index) {
	case LF_MW_BODY_PART_HEAD:
		out_slots[0] = LF_MW_PART_SLOT_HEAD;
		return 1;
	case LF_MW_BODY_PART_HAIR:
		out_slots[0] = LF_MW_PART_SLOT_HAIR;
		return 1;
	case LF_MW_BODY_PART_NECK:
		out_slots[0] = LF_MW_PART_SLOT_NECK;
		return 1;
	case LF_MW_BODY_PART_CHEST:
		out_slots[0] = LF_MW_PART_SLOT_CUIRASS;
		return 1;
	case LF_MW_BODY_PART_GROIN:
		out_slots[0] = LF_MW_PART_SLOT_GROIN;
		return 1;
	case LF_MW_BODY_PART_HAND:
		out_slots[0] = LF_MW_PART_SLOT_RIGHT_HAND;
		out_slots[1] = LF_MW_PART_SLOT_LEFT_HAND;
		return 2;
	case LF_MW_BODY_PART_WRIST:
		out_slots[0] = LF_MW_PART_SLOT_RIGHT_WRIST;
		out_slots[1] = LF_MW_PART_SLOT_LEFT_WRIST;
		return 2;
	case LF_MW_BODY_PART_FOREARM:
		out_slots[0] = LF_MW_PART_SLOT_RIGHT_FOREARM;
		out_slots[1] = LF_MW_PART_SLOT_LEFT_FOREARM;
		return 2;
	case LF_MW_BODY_PART_UPPER_ARM:
		out_slots[0] = LF_MW_PART_SLOT_RIGHT_UPPER_ARM;
		out_slots[1] = LF_MW_PART_SLOT_LEFT_UPPER_ARM;
		return 2;
	case LF_MW_BODY_PART_FOOT:
		out_slots[0] = LF_MW_PART_SLOT_RIGHT_FOOT;
		out_slots[1] = LF_MW_PART_SLOT_LEFT_FOOT;
		return 2;
	case LF_MW_BODY_PART_ANKLE:
		out_slots[0] = LF_MW_PART_SLOT_RIGHT_ANKLE;
		out_slots[1] = LF_MW_PART_SLOT_LEFT_ANKLE;
		return 2;
	case LF_MW_BODY_PART_KNEE:
		out_slots[0] = LF_MW_PART_SLOT_RIGHT_KNEE;
		out_slots[1] = LF_MW_PART_SLOT_LEFT_KNEE;
		return 2;
	case LF_MW_BODY_PART_UPPER_LEG:
		out_slots[0] = LF_MW_PART_SLOT_RIGHT_UPPER_LEG;
		out_slots[1] = LF_MW_PART_SLOT_LEFT_UPPER_LEG;
		return 2;
	case LF_MW_BODY_PART_CLAVICLE:
		out_slots[0] = LF_MW_PART_SLOT_RIGHT_PAULDRON;
		out_slots[1] = LF_MW_PART_SLOT_LEFT_PAULDRON;
		return 2;
	case LF_MW_BODY_PART_TAIL:
	default:
		out_slots[0] = LF_MW_PART_SLOT_TAIL;
		return 1;
	}
}

/* --- the plan --- */

static void
slot_clear(Slot *slot)
{
	g_clear_pointer(&slot->body_id, g_free);
	g_clear_pointer(&slot->model, g_free);
	g_clear_pointer(&slot->item, g_free);
	slot->kind = LF_MW_BODY_PART_KIND_SKIN;
}

LfMwBodyPlan *
lf_mw_body_plan_ref(LfMwBodyPlan *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_mw_body_plan_unref(LfMwBodyPlan *self)
{
	guint i;

	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	for (i = 0; i < LF_MW_PART_SLOT_COUNT; i++)
		slot_clear(&self->slots[i]);
	g_free(self->race);
	g_free(self);
}

static gboolean
id_is_first_person(const gchar *id)
{
	return id != NULL && g_str_has_suffix(id, ".1st");
}

/* skin part ranking: TRUE when @candidate should replace @current */
static gboolean
better_skin(
	const LfMwBodyPart *candidate,
	const LfMwBodyPart *current,
	gboolean            female,
	gboolean            first_person
){
	gboolean cand_sex;
	gboolean cur_sex;
	gboolean cand_1st;
	gboolean cur_1st;

	if (current == NULL)
		return TRUE;
	/* the right sex beats the fallback sex */
	cand_sex = ((candidate->flags & LF_MW_BODY_PART_FEMALE) != 0) == female;
	cur_sex = ((current->flags & LF_MW_BODY_PART_FEMALE) != 0) == female;
	if (cand_sex != cur_sex)
		return cand_sex;
	/* in first person ".1st" meshes beat the third-person ones */
	cand_1st = id_is_first_person(candidate->id);
	cur_1st = id_is_first_person(current->id);
	if (first_person && cand_1st != cur_1st)
		return cand_1st;
	/* otherwise the first by id (the list is sorted) stays */
	return FALSE;
}

static void
slot_set(
	Slot             *slot,
	const gchar      *body_id,
	const gchar      *model,
	const gchar      *item,
	LfMwBodyPartKind  kind
){
	slot_clear(slot);
	slot->body_id = g_strdup(body_id);
	slot->model = g_strdup(model);
	slot->item = g_strdup(item);
	slot->kind = kind;
}

/* the worn piece covering @ref, or nothing */
static void
wear_part(
	LfMwBodyPlan      *plan,
	LfMwCatalog       *catalog,
	const LfMwPartRef *ref,
	const gchar       *item,
	LfMwBodyPartKind   kind,
	gboolean           beast
){
	const gchar *body_id;
	LfMwBodyPart *part;

	if ((guint)ref->slot >= LF_MW_PART_SLOT_COUNT)
		return;
	if (plan->first_person && !lf_mw_part_slot_is_first_person(ref->slot))
		return;
	if (beast && (ref->slot == LF_MW_PART_SLOT_RIGHT_FOOT || ref->slot == LF_MW_PART_SLOT_LEFT_FOOT))
		return;
	body_id = plan->female && ref->female != NULL && *ref->female != '\0' ? ref->female : ref->male;
	part = lf_mw_catalog_get_body_part(catalog, body_id);
	if (part == NULL || part->model == NULL)
		return;
	slot_set(&plan->slots[ref->slot], part->id, part->model, item, kind);
}

LfMwBodyPlan *
lf_mw_body_assemble(
	LfMwCatalog        *catalog,
	const gchar        *race_id,
	gboolean            female,
	gboolean            first_person,
	guint               head,
	guint               hair,
	const gchar *const *worn,
	GError            **error
){
	g_autoptr(GPtrArray) parts = NULL;
	g_autoptr(GPtrArray) heads = NULL;
	g_autoptr(GPtrArray) hairs = NULL;
	LfMwBodyPart *best[LF_MW_BODY_PART_TAIL + 1];
	LfMwBodyPlan *plan;
	LfMwRace *race;
	gboolean beast;
	gboolean found;
	gboolean helmet;
	guint pass;
	guint i;

	g_return_val_if_fail(LF_IS_MW_CATALOG(catalog), NULL);
	g_return_val_if_fail(race_id != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	race = lf_mw_catalog_get_race(catalog, race_id);
	beast = race != NULL && (race->flags & LF_MW_RACE_BEAST) != 0;

	/* the race's skin: the best part per BODY index; heads and hair are
	 * lists to choose from */
	memset(best, 0, sizeof best);
	heads = g_ptr_array_new();
	hairs = g_ptr_array_new();
	found = FALSE;
	parts = lf_mw_catalog_get_body_parts(catalog);
	for (i = 0; i < parts->len; i++) {
		LfMwBodyPart *part = (LfMwBodyPart *)g_ptr_array_index(parts, i);

		if (part->kind != LF_MW_BODY_PART_KIND_SKIN || part->vampire || part->model == NULL ||
		    part->race == NULL || g_ascii_strcasecmp(part->race, race_id) != 0 ||
		    (guint)part->part > LF_MW_BODY_PART_TAIL)
			continue;
		if (!first_person && id_is_first_person(part->id))
			continue;
		found = TRUE;
		if (part->part == LF_MW_BODY_PART_HEAD || part->part == LF_MW_BODY_PART_HAIR) {
			if (((part->flags & LF_MW_BODY_PART_FEMALE) != 0) == female)
				g_ptr_array_add(part->part == LF_MW_BODY_PART_HEAD ? heads : hairs, part);
			continue;
		}
		if (better_skin(part, best[part->part], female, first_person))
			best[part->part] = part;
	}
	if (!found) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "Morrowind race \"%s\" has no body parts", race_id);
		return NULL;
	}

	plan = g_new0(LfMwBodyPlan, 1);
	plan->ref_count = 1;
	plan->race = g_strdup(race != NULL ? race->id : race_id);
	plan->female = female;
	plan->first_person = first_person;

	if (heads->len > 0)
		best[LF_MW_BODY_PART_HEAD] = (LfMwBodyPart *)g_ptr_array_index(heads, head % heads->len);
	if (hairs->len > 0)
		best[LF_MW_BODY_PART_HAIR] = (LfMwBodyPart *)g_ptr_array_index(hairs, hair % hairs->len);
	for (i = 0; i <= LF_MW_BODY_PART_TAIL; i++) {
		LfMwPartSlot slots[2];
		guint n;
		guint s;

		if (best[i] == NULL)
			continue;
		n = lf_mw_body_part_index_get_slots((LfMwBodyPartIndex)i, slots);
		for (s = 0; s < n; s++) {
			if (first_person && !lf_mw_part_slot_is_first_person(slots[s]))
				continue;
			slot_set(&plan->slots[slots[s]], best[i]->id, best[i]->model, NULL,
			         LF_MW_BODY_PART_KIND_SKIN);
		}
	}

	/* clothing in the first pass, armour over it in the second */
	helmet = FALSE;
	for (pass = 0; pass < 2 && worn != NULL; pass++) {
		for (i = 0; worn[i] != NULL; i++) {
			guint p;

			if (pass == 0) {
				LfMwClothing *clothing = lf_mw_catalog_get_clothing(catalog, worn[i]);

				for (p = 0; clothing != NULL && p < clothing->n_parts; p++)
					wear_part(plan, catalog, &clothing->parts[p], clothing->id,
					          LF_MW_BODY_PART_KIND_CLOTHING, beast);
			} else {
				LfMwArmor *armor = lf_mw_catalog_get_armor(catalog, worn[i]);

				/* beast races cannot wear helmets or boots (AODT 0 and 5) */
				if (armor != NULL && beast && (armor->type == 0 || armor->type == 5))
					continue;
				for (p = 0; armor != NULL && p < armor->n_parts; p++) {
					wear_part(plan, catalog, &armor->parts[p], armor->id,
					          LF_MW_BODY_PART_KIND_ARMOR, beast);
					if (armor->parts[p].slot == LF_MW_PART_SLOT_HEAD)
						helmet = TRUE;
				}
			}
		}
	}
	if (helmet)
		slot_clear(&plan->slots[LF_MW_PART_SLOT_HAIR]);
	return plan;
}

const gchar *
lf_mw_body_plan_get_race(LfMwBodyPlan *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->race;
}

gboolean
lf_mw_body_plan_is_female(LfMwBodyPlan *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->female;
}

gboolean
lf_mw_body_plan_is_first_person(LfMwBodyPlan *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->first_person;
}

const gchar *
lf_mw_body_plan_get_model(
	LfMwBodyPlan *self,
	LfMwPartSlot  slot
){
	g_return_val_if_fail(self != NULL, NULL);
	if ((guint)slot >= LF_MW_PART_SLOT_COUNT)
		return NULL;
	return self->slots[slot].model;
}

const gchar *
lf_mw_body_plan_get_body_id(
	LfMwBodyPlan *self,
	LfMwPartSlot  slot
){
	g_return_val_if_fail(self != NULL, NULL);
	if ((guint)slot >= LF_MW_PART_SLOT_COUNT)
		return NULL;
	return self->slots[slot].body_id;
}

LfMwBodyPartKind
lf_mw_body_plan_get_kind(
	LfMwBodyPlan *self,
	LfMwPartSlot  slot
){
	g_return_val_if_fail(self != NULL, LF_MW_BODY_PART_KIND_SKIN);
	if ((guint)slot >= LF_MW_PART_SLOT_COUNT)
		return LF_MW_BODY_PART_KIND_SKIN;
	return self->slots[slot].kind;
}

const gchar *
lf_mw_body_plan_get_item(
	LfMwBodyPlan *self,
	LfMwPartSlot  slot
){
	g_return_val_if_fail(self != NULL, NULL);
	if ((guint)slot >= LF_MW_PART_SLOT_COUNT)
		return NULL;
	return self->slots[slot].item;
}

guint
lf_mw_body_plan_count_parts(LfMwBodyPlan *self)
{
	guint n;
	guint i;

	g_return_val_if_fail(self != NULL, 0);
	n = 0;
	for (i = 0; i < LF_MW_PART_SLOT_COUNT; i++)
		if (self->slots[i].model != NULL)
			n++;
	return n;
}
