/*
 * lf-society-common.c - helpers shared by the society and building code (U6.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-society-private.h.  The holiday calendar ports Daggerfall
 * Unity's FormulaHelper.GetHolidayId and the message helpers its
 * TextProvider.GetRSCTokens / GetRandomTokens (MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop).  The FALL.EXE name pool is
 * librefall's own: classic keeps its building name words, rank titles
 * and deity descriptions in one run of NUL-terminated strings, which
 * the fingerprint of data/tables/buildings.yaml finds in the user's
 * file; nothing of it is stored in the repository.
 */

#include "librefall.h"
#include "society/lf-society-private.h"

#include <string.h>

/* how far the pool is read around its first entry */
#define NAME_POOL_BACK      (400)
#define NAME_POOL_FORWARD   (1000)
#define NAME_POOL_MAX_LEN   (64)

/* object data keys on the session */
#define TEXT_RSC_KEY        "lf-society-text-rsc"
#define TEXT_RSC_MISSING    "lf-society-text-rsc-missing"

/* --- tables --- */

static LfTables *
tables_or_default(LfTables *tables)
{
	return tables != NULL ? tables : lf_tables_get_default();
}

GVariant *
lf_society_table_node(
	LfTables    *tables,
	const gchar *table,
	const gchar *path
){
	return lf_tables_lookup(tables_or_default(tables), table, path);
}

gint
lf_society_table_int(
	LfTables    *tables,
	const gchar *table,
	const gchar *path,
	gint         fallback
){
	gint64 value;

	if (!lf_tables_lookup_int(tables_or_default(tables), table, path, &value))
		return fallback;
	return (gint)value;
}

gboolean
lf_society_table_bool(
	LfTables    *tables,
	const gchar *table,
	const gchar *path,
	gboolean     fallback
){
	g_autoptr(GVariant) node = NULL;

	node = lf_tables_lookup(tables_or_default(tables), table, path);
	if (node == NULL || !g_variant_is_of_type(node, G_VARIANT_TYPE_BOOLEAN))
		return fallback;
	return g_variant_get_boolean(node);
}

/* the integer inside a "v" element or a plain "x", FALSE when not one */
static gboolean
variant_to_int(
	GVariant *value,
	gint     *out
){
	g_autoptr(GVariant) inner = NULL;

	if (g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
		inner = g_variant_get_variant(value);
		value = inner;
	}
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64)) {
		*out = (gint)g_variant_get_int64(value);
		return TRUE;
	}
	return FALSE;
}

GArray *
lf_society_table_ints(
	LfTables    *tables,
	const gchar *table,
	const gchar *path
){
	g_autoptr(GVariant) node = NULL;
	GArray *out;
	gsize i;

	out = g_array_new(FALSE, FALSE, sizeof(gint));
	node = lf_tables_lookup(tables_or_default(tables), table, path);
	if (node == NULL || !g_variant_is_of_type(node, G_VARIANT_TYPE("av")))
		return out;
	for (i = 0; i < g_variant_n_children(node); i++) {
		g_autoptr(GVariant) child = NULL;
		gint value;

		child = g_variant_get_child_value(node, i);
		if (variant_to_int(child, &value))
			g_array_append_val(out, value);
	}
	return out;
}

GArray *
lf_society_table_skills(
	LfTables    *tables,
	const gchar *table,
	const gchar *path
){
	g_autoptr(GVariant) node = NULL;
	GArray *out;
	gsize i;

	out = g_array_new(FALSE, FALSE, sizeof(LfSkill));
	node = lf_tables_lookup(tables_or_default(tables), table, path);
	if (node == NULL || !g_variant_is_of_type(node, G_VARIANT_TYPE("av")))
		return out;
	for (i = 0; i < g_variant_n_children(node); i++) {
		g_autoptr(GVariant) child = NULL;
		g_autoptr(GVariant) inner = NULL;
		gint value;

		child = g_variant_get_child_value(node, i);
		inner = g_variant_get_variant(child);
		if (!g_variant_is_of_type(inner, G_VARIANT_TYPE_STRING))
			continue;
		if (lf_enum_from_nick(LF_TYPE_SKILL, g_variant_get_string(inner, NULL), &value)) {
			LfSkill skill;

			skill = (LfSkill)value;
			g_array_append_val(out, skill);
		}
	}
	return out;
}

gint
lf_society_variant_int(
	GVariant    *dict,
	const gchar *key,
	gint         fallback
){
	g_autoptr(GVariant) value = NULL;
	gint out;

	if (dict == NULL || !g_variant_is_of_type(dict, G_VARIANT_TYPE_VARDICT))
		return fallback;
	value = g_variant_lookup_value(dict, key, NULL);
	if (value == NULL || !variant_to_int(value, &out))
		return fallback;
	return out;
}

const gchar *
lf_society_variant_string(
	GVariant    *dict,
	const gchar *key
){
	const gchar *out;

	if (dict == NULL || !g_variant_is_of_type(dict, G_VARIANT_TYPE_VARDICT))
		return NULL;
	if (!g_variant_lookup(dict, key, "&s", &out))
		return NULL;
	return out;
}

/* --- the FALL.EXE name pool --- */

struct _LfSocietyNamePool {
	gint        ref_count;
	gchar      *variant;
	GPtrArray  *strings;   /* gchar*, UTF-8, ordinal = index - zero */
	gint        zero;      /* index of ordinal 0 */
	GHashTable *lists;     /* list name -> GPtrArray of borrowed strings */
};

/* a printable classic string of 1 .. NAME_POOL_MAX_LEN bytes at @p, its length or -1 */
static gint
string_length_at(
	const guint8 *data,
	gsize         size,
	gsize         p
){
	gsize i;

	for (i = p; i < size && i - p <= NAME_POOL_MAX_LEN; i++) {
		if (data[i] == 0)
			return (gint)(i - p);
		if (data[i] < 0x20 || data[i] == 0x7f)
			return -1;
	}
	return -1;
}

/*
 * find_anchor:
 * The offset of ordinal 0: the string right after a run of
 * NUL-terminated strings whose lengths are @fingerprint.  Every start
 * just after a NUL is tried; the first match wins.
 */
static gssize
find_anchor(
	const guint8 *data,
	gsize         size,
	const GArray *fingerprint
){
	gsize start;

	if (fingerprint->len == 0)
		return -1;
	for (start = 1; start < size; start++) {
		gsize p;
		guint k;

		if (data[start - 1] != 0)
			continue;
		p = start;
		for (k = 0; k < fingerprint->len; k++) {
			gint length;

			length = string_length_at(data, size, p);
			if (length < 0 || length != g_array_index(fingerprint, gint, k))
				break;
			p += (gsize)length + 1;
		}
		if (k == fingerprint->len && p < size)
			return (gssize)p;
	}
	return -1;
}

/* a classic (Latin-1) string as UTF-8 */
static gchar *
classic_to_utf8(
	const guint8 *data,
	gsize         length
){
	gchar *utf8;

	utf8 = g_convert((const gchar *)data, (gssize)length, "UTF-8", "ISO-8859-1", NULL, NULL,
	                 NULL);
	return utf8 != NULL ? utf8 : g_strndup((const gchar *)data, length);
}

/* reads the strings around @anchor into the pool */
static void
read_pool_strings(
	LfSocietyNamePool *pool,
	const guint8      *data,
	gsize              size,
	gsize              anchor
){
	GPtrArray *back;
	gsize p;
	guint i;

	/* backwards: each string ends at the NUL before the previous start */
	back = g_ptr_array_new();
	p = anchor;
	for (i = 0; i < NAME_POOL_BACK && p >= 2; i++) {
		gsize end;
		gsize begin;

		end = p - 1;          /* the NUL ending the previous string */
		begin = end;
		while (begin > 0 && data[begin - 1] != 0)
			begin--;
		g_ptr_array_add(back, classic_to_utf8(data + begin, end - begin));
		p = begin;
		if (begin == 0)
			break;
	}
	for (i = back->len; i > 0; i--)
		g_ptr_array_add(pool->strings, g_ptr_array_index(back, i - 1));
	g_ptr_array_free(back, TRUE);
	pool->zero = (gint)pool->strings->len;

	/* forwards */
	p = anchor;
	for (i = 0; i < NAME_POOL_FORWARD && p < size; i++) {
		const guint8 *nul;
		gsize length;

		nul = (const guint8 *)memchr(data + p, 0, size - p);
		length = nul != NULL ? (gsize)(nul - (data + p)) : size - p;
		g_ptr_array_add(pool->strings, classic_to_utf8(data + p, length));
		p += length + 1;
	}
}

/* every [ordinal, length] check of @variant holds */
static gboolean
variant_matches(
	LfSocietyNamePool *pool,
	GVariant          *variant
){
	g_autoptr(GVariant) checks = NULL;
	gsize i;

	checks = g_variant_lookup_value(variant, "checks", G_VARIANT_TYPE("av"));
	if (checks == NULL)
		return TRUE;
	for (i = 0; i < g_variant_n_children(checks); i++) {
		g_autoptr(GVariant) item = NULL;
		g_autoptr(GVariant) pair = NULL;
		g_autoptr(GVariant) a = NULL;
		g_autoptr(GVariant) b = NULL;
		const gchar *text;
		gint ordinal;
		gint length;

		item = g_variant_get_child_value(checks, i);
		pair = g_variant_get_variant(item);
		if (!g_variant_is_of_type(pair, G_VARIANT_TYPE("av")) || g_variant_n_children(pair) != 2)
			return FALSE;
		a = g_variant_get_child_value(pair, 0);
		b = g_variant_get_child_value(pair, 1);
		if (!variant_to_int(a, &ordinal) || !variant_to_int(b, &length))
			return FALSE;
		text = lf_society_name_pool_get(pool, ordinal);
		if (text == NULL || (gint)strlen(text) != length)
			return FALSE;
	}
	return TRUE;
}

/* the variant's lists, resolved to borrowed strings */
static void
read_pool_lists(
	LfSocietyNamePool *pool,
	GVariant          *variant
){
	g_autoptr(GVariant) lists = NULL;
	GVariantIter iter;
	const gchar *key;
	GVariant *value;

	lists = g_variant_lookup_value(variant, "lists", G_VARIANT_TYPE_VARDICT);
	if (lists == NULL)
		return;
	g_variant_iter_init(&iter, lists);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		GPtrArray *words;
		gsize i;

		words = g_ptr_array_new();
		if (g_variant_is_of_type(value, G_VARIANT_TYPE("av"))) {
			for (i = 0; i < g_variant_n_children(value); i++) {
				g_autoptr(GVariant) child = NULL;
				const gchar *word;
				gint ordinal;

				child = g_variant_get_child_value(value, i);
				if (!variant_to_int(child, &ordinal))
					continue;
				word = lf_society_name_pool_get(pool, ordinal);
				if (word != NULL && word[0] != '\0')
					g_ptr_array_add(words, (gpointer)word);
			}
		}
		g_variant_unref(value);
		if (words->len > 0)
			g_hash_table_insert(pool->lists, g_strdup(key), words);
		else
			g_ptr_array_free(words, TRUE);
	}
}

LfSocietyNamePool *
lf_society_name_pool_new(
	GBytes   *exe,
	LfTables *tables
){
	g_autoptr(GArray) fingerprint = NULL;
	g_autoptr(GVariant) variants = NULL;
	g_autoptr(LfSocietyNamePool) pool = NULL;
	const guint8 *data;
	gsize size;
	gssize anchor;
	gsize i;

	g_return_val_if_fail(exe != NULL, NULL);

	/* the run of strings */
	data = (const guint8 *)g_bytes_get_data(exe, &size);
	fingerprint = lf_society_table_ints(tables, "buildings", "name-pool/fingerprint");
	anchor = find_anchor(data, size, fingerprint);
	if (anchor < 0) {
		g_debug("society: FALL.EXE has no name pool");
		return NULL;
	}
	pool = g_new0(LfSocietyNamePool, 1);
	pool->ref_count = 1;
	pool->strings = g_ptr_array_new_with_free_func(g_free);
	pool->lists = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                    (GDestroyNotify)g_ptr_array_unref);
	read_pool_strings(pool, data, size, (gsize)anchor);

	/* the first variant whose checks hold */
	variants = lf_society_table_node(tables, "buildings", "name-pool/variants");
	if (variants == NULL || !g_variant_is_of_type(variants, G_VARIANT_TYPE("av")))
		return NULL;
	for (i = 0; i < g_variant_n_children(variants); i++) {
		g_autoptr(GVariant) item = NULL;
		g_autoptr(GVariant) variant = NULL;
		const gchar *name;

		item = g_variant_get_child_value(variants, i);
		variant = g_variant_get_variant(item);
		if (!g_variant_is_of_type(variant, G_VARIANT_TYPE_VARDICT) ||
		    !variant_matches(pool, variant))
			continue;
		name = lf_society_variant_string(variant, "name");
		pool->variant = g_strdup(name != NULL ? name : "?");
		read_pool_lists(pool, variant);
		return g_steal_pointer(&pool);
	}
	g_debug("society: FALL.EXE name pool of an unknown release");
	return NULL;
}

LfSocietyNamePool *
lf_society_name_pool_new_for_vfs(
	LfVfs    *vfs,
	LfTables *tables
){
	g_autofree gchar *path = NULL;
	g_autoptr(GMappedFile) mapped = NULL;
	g_autoptr(GBytes) bytes = NULL;

	if (vfs == NULL)
		return NULL;
	path = lf_items_file_find(vfs);
	if (path == NULL)
		return NULL;
	mapped = g_mapped_file_new(path, FALSE, NULL);
	if (mapped == NULL)
		return NULL;
	bytes = g_mapped_file_get_bytes(mapped);
	return lf_society_name_pool_new(bytes, tables);
}

LfSocietyNamePool *
lf_society_name_pool_ref(LfSocietyNamePool *pool)
{
	g_return_val_if_fail(pool != NULL, NULL);

	pool->ref_count++;
	return pool;
}

void
lf_society_name_pool_unref(LfSocietyNamePool *pool)
{
	if (pool == NULL || --pool->ref_count > 0)
		return;
	g_hash_table_unref(pool->lists);
	g_ptr_array_unref(pool->strings);
	g_free(pool->variant);
	g_free(pool);
}

const gchar *
lf_society_name_pool_get_variant(LfSocietyNamePool *pool)
{
	g_return_val_if_fail(pool != NULL, NULL);

	return pool->variant;
}

const gchar *
lf_society_name_pool_get(
	LfSocietyNamePool *pool,
	gint               ordinal
){
	gint index;

	g_return_val_if_fail(pool != NULL, NULL);

	index = pool->zero + ordinal;
	if (index < 0 || index >= (gint)pool->strings->len)
		return NULL;
	return (const gchar *)g_ptr_array_index(pool->strings, (guint)index);
}

GPtrArray *
lf_society_name_pool_get_list(
	LfSocietyNamePool *pool,
	const gchar       *list
){
	g_return_val_if_fail(pool != NULL, NULL);
	g_return_val_if_fail(list != NULL, NULL);

	return (GPtrArray *)g_hash_table_lookup(pool->lists, list);
}

/* --- the calendar --- */

/* buildings.yaml holidays, read once */
typedef struct {
	GArray *regions;
	GArray *days;
} HolidayTable;

static const HolidayTable *
holiday_table(void)
{
	static HolidayTable *table;

	if (g_once_init_enter_pointer(&table)) {
		HolidayTable *loaded;

		loaded = g_new0(HolidayTable, 1);
		loaded->regions = lf_society_table_ints(NULL, "buildings", "holidays/regions");
		loaded->days = lf_society_table_ints(NULL, "buildings", "holidays/days");
		g_once_init_leave_pointer(&table, loaded);
	}
	return table;
}

/*
 * lf_society_holiday_id:
 * GetHolidayId: the day of the classic year (1 .. 360) against the
 * holiday table; a region value of 255 is every region, others are the
 * 1-based region index.  Days past 355 hold no holiday.
 */
gint
lf_society_holiday_id(
	guint32 minutes,
	gint    region
){
	const HolidayTable *table;
	guint32 day_of_year;
	guint i;

	table = holiday_table();
	day_of_year = minutes % 518400u / 1440u + 1u;
	if (day_of_year > 355u)
		return 0;
	for (i = 0; i < table->regions->len && i < table->days->len; i++) {
		gint celebrated;

		celebrated = g_array_index(table->regions, gint, i);
		if ((celebrated == 255 || celebrated == region + 1) &&
		    (guint32)g_array_index(table->days, gint, i) == day_of_year)
			return (gint)i + 1;
	}
	return 0;
}

gint
lf_society_holiday_named(const gchar *name)
{
	g_autofree gchar *path = NULL;

	g_return_val_if_fail(name != NULL, -1);

	path = g_strdup_printf("holidays/%s", name);
	return lf_society_table_int(NULL, "buildings", path, -1);
}

gint
lf_society_current_region(LfSession *session)
{
	LfWorld *world;
	LfLocation *location;

	if (session == NULL)
		return -1;
	world = lf_session_get_world(session);
	location = world != NULL ? lf_world_get_location(world) : NULL;
	if (location == NULL) {
		LfBuildingDirectory *buildings;

		/* the town the building directory follows */
		buildings = lf_session_get_buildings(session);
		location = buildings != NULL ? lf_building_directory_get_location(buildings) : NULL;
	}
	return location != NULL ? (gint)lf_location_get_region_index(location) : -1;
}

/* --- TEXT.RSC messages --- */

LfTextRsc *
lf_society_text_rsc(LfSession *session)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfTextRsc *text;
	LfVfs *vfs;

	if (session == NULL)
		return NULL;
	text = (LfTextRsc *)g_object_get_data(G_OBJECT(session), TEXT_RSC_KEY);
	if (text != NULL)
		return text;
	if (g_object_get_data(G_OBJECT(session), TEXT_RSC_MISSING) != NULL)
		return NULL;

	/* once per session; a missing file is remembered */
	vfs = lf_session_get_vfs(session);
	bytes = vfs != NULL ? lf_vfs_map_arena2(vfs, "TEXT.RSC", &error) : NULL;
	text = bytes != NULL ? lf_text_rsc_new_from_bytes(bytes, &error) : NULL;
	if (text == NULL) {
		g_debug("society: no TEXT.RSC: %s", error != NULL ? error->message : "no data");
		g_object_set_data(G_OBJECT(session), TEXT_RSC_MISSING, GINT_TO_POINTER(1));
		return NULL;
	}
	g_object_set_data_full(G_OBJECT(session), TEXT_RSC_KEY, text, g_object_unref);
	return text;
}

gchar *
lf_society_expand_known(
	const gchar    *text,
	LfMacroContext *context
){
	GString *out;
	const gchar *p;

	if (text == NULL)
		return NULL;
	if (context == NULL)
		return g_strdup(text);
	out = g_string_new(NULL);
	p = text;
	while (*p != '\0') {
		g_autofree gchar *macro = NULL;
		g_autofree gchar *value = NULL;
		const gchar *end;

		if (*p != '%') {
			g_string_append_c(out, *p++);
			continue;
		}
		end = p + 1;
		while (g_ascii_isalnum(*end))
			end++;
		macro = g_strndup(p, (gsize)(end - p));
		value = end > p + 1 ? lf_macro_context_resolve(context, macro) : NULL;
		g_string_append(out, value != NULL ? value : macro);
		p = end;
	}
	return g_string_free(out, FALSE);
}

/* the session's macros over a line, after the context's own */
static gchar *
expand_line(
	LfSession      *session,
	const gchar    *line,
	LfMacroContext *context
){
	g_autofree gchar *known = NULL;
	LfMacros *macros;

	known = lf_society_expand_known(line, context);
	macros = session != NULL ? lf_session_get_macros(session) : NULL;
	if (macros == NULL)
		return g_steal_pointer(&known);
	return lf_macros_expand(macros, known, context);
}

gchar **
lf_society_text_lines(
	LfSession      *session,
	guint           id,
	gboolean        random_variant,
	LfMacroContext *context
){
	g_autoptr(GPtrArray) tokens = NULL;
	GPtrArray *lines;
	LfTextRsc *text;
	guint variants;
	guint chosen;
	guint current;
	guint i;

	text = lf_society_text_rsc(session);
	if (text == NULL)
		return NULL;
	tokens = lf_text_rsc_get_tokens(text, id, NULL);
	if (tokens == NULL)
		return NULL;

	/* GetRandomTokens: one of the subrecords */
	variants = 1;
	for (i = 0; i < tokens->len; i++) {
		const LfTextToken *token;

		token = (const LfTextToken *)g_ptr_array_index(tokens, i);
		if (token->type == LF_TEXT_TOKEN_SUBRECORD_SEPARATOR)
			variants++;
	}
	chosen = 0;
	if (random_variant && variants > 1 && session != NULL)
		chosen = (guint)lf_session_random_int_range(session, 0, (gint32)variants);

	/* the subrecord's text tokens, one line each; a centring token
	 * after a line marks it */
	lines = g_ptr_array_new_with_free_func(g_free);
	current = 0;
	for (i = 0; i < tokens->len; i++) {
		const LfTextToken *token;

		token = (const LfTextToken *)g_ptr_array_index(tokens, i);
		if (token->type == LF_TEXT_TOKEN_SUBRECORD_SEPARATOR) {
			current++;
			continue;
		}
		if (token->type == LF_TEXT_TOKEN_END_OF_RECORD)
			break;
		if (current != chosen)
			continue;
		if (token->type == LF_TEXT_TOKEN_TEXT && token->text != NULL) {
			g_ptr_array_add(lines, expand_line(session, token->text, context));
		} else if (token->type == LF_TEXT_TOKEN_JUSTIFY_CENTER && lines->len > 0) {
			gchar *last;

			last = (gchar *)g_ptr_array_index(lines, lines->len - 1);
			if (!g_str_has_prefix(last, "<ce>")) {
				g_ptr_array_index(lines, lines->len - 1) = g_strconcat("<ce>", last, NULL);
				g_free(last);
			}
		}
	}
	if (lines->len == 0) {
		g_ptr_array_free(lines, TRUE);
		return NULL;
	}
	g_ptr_array_set_free_func(lines, NULL);
	g_ptr_array_add(lines, NULL);
	return (gchar **)g_ptr_array_free(lines, FALSE);
}

gchar **
lf_society_text_or(
	LfSession      *session,
	guint           id,
	gboolean        random_variant,
	LfMacroContext *context,
	const gchar    *fallback
){
	gchar **lines;
	gchar *one[2];

	lines = id != 0 ? lf_society_text_lines(session, id, random_variant, context) : NULL;
	if (lines != NULL)
		return lines;
	one[0] = expand_line(session, fallback != NULL ? fallback : "", context);
	one[1] = NULL;
	lines = g_strdupv(one);
	g_free(one[0]);
	return lines;
}

void
lf_society_post_lines(
	LfSession          *session,
	const gchar *const *lines
){
	guint i;

	if (session == NULL || lines == NULL)
		return;
	for (i = 0; lines[i] != NULL; i++) {
		const gchar *line;

		line = lines[i];
		if (g_str_has_prefix(line, "<ce>"))
			line += strlen("<ce>");
		if (line[0] != '\0')
			lf_session_post_message(session, line);
	}
}

/* --- the player --- */

gint
lf_society_permanent_skill(
	LfEntity *entity,
	LfSkill   skill
){
	LfEffectManager *effects;
	gint value;

	if (entity == NULL || skill == LF_SKILL_NONE)
		return 0;
	value = lf_entity_get_skill(entity, skill);
	effects = lf_entity_get_effects(entity);
	if (effects != NULL)
		value -= lf_effect_manager_get_skill_mod(effects, skill);
	return value;
}

guint32
lf_society_classic_now(LfSession *session)
{
	LfWorldTime *clock;

	clock = session != NULL ? lf_session_get_world_time(session) : NULL;
	return clock != NULL ? lf_world_time_to_classic(clock) : 0u;
}
