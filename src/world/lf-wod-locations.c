/*
 * lf-wod-locations.c - World of Daggerfall's locations in the streamed overworld
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Re-derived, not ported: Location Loader (the mod World of Daggerfall's
 * locations are written for) has no licence, so neither its code nor
 * World of Daggerfall's C# was read.  What follows comes from the data
 * in the player's bundles (the prefab documents, the placement lists,
 * which of their names resolve to what), World of Daggerfall's README
 * and the mods' public descriptions; docs/world/wod-locations.org lists
 * each inference and the evidence for it.  Daggerfall Unity (MIT)
 * conventions used: the terrain tile of 256 Daggerfall units (128 per
 * map pixel), Unity's left-handed space and quaternions, RMB block
 * layout, TEXTURE.199 editor markers (RDBLayout) and the TEXTURE.210
 * lights (RMBLayout.AddLight).
 *
 * The index: every placement row, sorted by map pixel (rows of a pixel
 * keep their list order), with a parallel key array for the binary
 * search; prefabs by lower-case name.  It is sorted on the first query
 * and only read afterwards, so the terrain workers may flatten with it.
 */

#include "librefall.h"
#include "world/lf-wod-locations-private.h"
#include "world/lf-scene-geometry-private.h"
#include "world/lf-scene-private.h"
#include "world/lf-lighting-private.h"
#include "world/lf-location-builder-private.h"
#include "world/lf-terrain-rivers-private.h"

#include <json-glib/json-glib.h>
#include <math.h>
#include <string.h>

/* world map size in pixels (MapsFile) */
#define MAP_WIDTH   (1000)
#define MAP_HEIGHT  (500)
#define TDIM        (LF_TERRAIN_TILEMAP_DIM)
#define HDIM        (LF_TERRAIN_HEIGHTMAP_DIM)

/* TEXTURE.199 editor markers (DFU MaterialReader / RDBLayout) */
#define EDITOR_RANDOM_ENEMY    (15)
#define EDITOR_FIXED_ENEMY     (16)
#define EDITOR_RANDOM_TREASURE (19)
#define EDITOR_LADDER_BOTTOM   (21)
#define EDITOR_LADDER_TOP      (22)

/* the cache on an LfVfs */
#define VFS_KEY          "lf-wod-locations"
#define VFS_OVERLAYS_KEY "lf-wod-locations-overlays"

G_DEFINE_ENUM_TYPE(LfWodObjectKind, lf_wod_object_kind,
	G_DEFINE_ENUM_VALUE(LF_WOD_OBJECT_MODEL, "model"),
	G_DEFINE_ENUM_VALUE(LF_WOD_OBJECT_BILLBOARD, "billboard"),
	G_DEFINE_ENUM_VALUE(LF_WOD_OBJECT_EDITOR, "editor"),
	G_DEFINE_ENUM_VALUE(LF_WOD_OBJECT_LOCATION, "location"),
	G_DEFINE_ENUM_VALUE(LF_WOD_OBJECT_PREFAB, "prefab"),
	G_DEFINE_ENUM_VALUE(LF_WOD_OBJECT_BLOCK, "block"))

G_DEFINE_ENUM_TYPE(LfWodPlacementKind, lf_wod_placement_kind,
	G_DEFINE_ENUM_VALUE(LF_WOD_PLACEMENT_GROUND, "ground"),
	G_DEFINE_ENUM_VALUE(LF_WOD_PLACEMENT_OVERLAPPING, "overlapping"),
	G_DEFINE_ENUM_VALUE(LF_WOD_PLACEMENT_PORT, "port"),
	G_DEFINE_ENUM_VALUE(LF_WOD_PLACEMENT_BRIDGE, "bridge"))

G_DEFINE_BOXED_TYPE(LfWodObject, lf_wod_object, lf_wod_object_copy, lf_wod_object_free)
G_DEFINE_BOXED_TYPE(LfWodPlacement, lf_wod_placement, lf_wod_placement_copy, lf_wod_placement_free)

/* the strings in both records are interned, so a copy is a memcpy */
LfWodObject *
lf_wod_object_copy(const LfWodObject *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return (LfWodObject *)g_memdup2(self, sizeof(*self));
}

void
lf_wod_object_free(LfWodObject *self)
{
	g_free(self);
}

LfWodPlacement *
lf_wod_placement_copy(const LfWodPlacement *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return (LfWodPlacement *)g_memdup2(self, sizeof(*self));
}

void
lf_wod_placement_free(LfWodPlacement *self)
{
	g_free(self);
}

/* ------------------------------------------------------------------ */
/* the object                                                         */
/* ------------------------------------------------------------------ */

typedef struct {
	gchar  *name;
	gint    width;
	gint    height;
	GArray *objects;   /* LfWodObject */
	/* the wod-docks unit: the cells its geometry covers seen from above
	 * (Unity local tiles from (ext_x0, ext_y0), ext_w x ext_h), NULL
	 * until measured (lf_wod_locations_measure_docks()) */
	gint    ext_x0;
	gint    ext_y0;
	gint    ext_w;
	gint    ext_h;
	guint8 *ext_mask;
} Prefab;

/* a placement before sorting: its pixel key and list order */
typedef struct {
	guint          key;
	guint          seq;
	LfWodPlacement p;
} Entry;

struct _LfWodLocations {
	GObject     parent_instance;

	GHashTable *prefabs;        /* lower-case name -> Prefab* */
	GArray     *entries;        /* Entry, until sorted */
	GArray     *placements;     /* LfWodPlacement, sorted by pixel */
	GArray     *keys;           /* guint pixel key per placement */
	gboolean    sorted;
	guint       lists;
	guint       skipped;
	guint       skipped_objects;
	guint       unresolved;
	guint       pixels;
	GHashTable *reported;       /* names already logged as missing */
	GMutex      measure_lock;   /* the docks are measured once (wod-docks) */
	gboolean    measured;
};

G_DEFINE_FINAL_TYPE(LfWodLocations, lf_wod_locations, G_TYPE_OBJECT)

static void
prefab_free(gpointer data)
{
	Prefab *p;

	p = (Prefab *)data;
	g_free(p->name);
	g_array_unref(p->objects);
	g_free(p->ext_mask);
	g_free(p);
}

static void
lf_wod_locations_finalize(GObject *object)
{
	LfWodLocations *self;

	self = LF_WOD_LOCATIONS(object);
	g_hash_table_unref(self->prefabs);
	g_array_unref(self->entries);
	g_array_unref(self->placements);
	g_array_unref(self->keys);
	g_hash_table_unref(self->reported);
	g_mutex_clear(&self->measure_lock);
	G_OBJECT_CLASS(lf_wod_locations_parent_class)->finalize(object);
}

static void
lf_wod_locations_class_init(LfWodLocationsClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_wod_locations_finalize;
}

static void
lf_wod_locations_init(LfWodLocations *self)
{
	self->prefabs = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, prefab_free);
	self->entries = g_array_new(FALSE, FALSE, sizeof(Entry));
	self->placements = g_array_new(FALSE, FALSE, sizeof(LfWodPlacement));
	self->keys = g_array_new(FALSE, FALSE, sizeof(guint));
	self->reported = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_mutex_init(&self->measure_lock);
	self->sorted = TRUE;
}

LfWodLocations *
lf_wod_locations_new(void)
{
	return (LfWodLocations *)g_object_new(LF_TYPE_WOD_LOCATIONS, NULL);
}

static guint
pixel_key(
	gint x,
	gint y
){
	return (guint)y * MAP_WIDTH + (guint)x;
}

static Prefab *
find_prefab(
	LfWodLocations *self,
	const gchar    *name
){
	g_autofree gchar *lower = NULL;

	lower = g_ascii_strdown(name, -1);
	return (Prefab *)g_hash_table_lookup(self->prefabs, lower);
}

/* ------------------------------------------------------------------ */
/* number parsing                                                     */
/* ------------------------------------------------------------------ */

/* a whole trimmed string as a float (C locale) */
static gboolean
parse_float(
	const gchar *text,
	gfloat      *out
){
	g_autofree gchar *copy = NULL;
	gchar *end;
	gdouble v;

	if (text == NULL)
		return FALSE;
	copy = g_strstrip(g_strdup(text));
	if (copy[0] == '\0')
		return FALSE;
	v = g_ascii_strtod(copy, &end);
	if (*end != '\0' || !isfinite(v))
		return FALSE;
	*out = (gfloat)v;
	return TRUE;
}

/* a whole trimmed string as an integer; "88.0" reads as 88 */
static gboolean
parse_int(
	const gchar *text,
	gint        *out
){
	gfloat v;

	if (!parse_float(text, &v) || v != floorf(v) || v < (gfloat)G_MININT32 || v > (gfloat)G_MAXINT32)
		return FALSE;
	*out = (gint)v;
	return TRUE;
}

/* "archive.record" */
static gboolean
parse_flat_name(
	const gchar *name,
	gint        *archive,
	gint        *record
){
	g_auto(GStrv) parts = NULL;

	parts = g_strsplit(name, ".", -1);
	if (g_strv_length(parts) != 2)
		return FALSE;
	if (!parse_int(parts[0], archive) || !parse_int(parts[1], record))
		return FALSE;
	return *archive >= 0 && *archive < 4096 && *record >= 0 && *record < 4096;
}

/* ------------------------------------------------------------------ */
/* location prefabs ("<locationPrefab>" documents)                    */
/* ------------------------------------------------------------------ */

typedef struct {
	const gchar *prefab;      /* for the logs */
	gint         width;
	gint         height;
	gboolean     have_root;
	gboolean     in_object;
	gboolean     object_bad;  /* a field of the current object did not read */
	gint         type;        /* -1: none given */
	LfWodObject  object;
	gchar       *name;        /* the current object's <name> */
	gchar       *extra;       /* its <extraData> */
	GString     *text;
	GArray      *objects;
	guint        skipped;
} PrefabParse;

static void
object_reset(PrefabParse *pp)
{
	memset(&pp->object, 0, sizeof(pp->object));
	pp->object.rotation[3] = 1.0f;
	pp->object.scale[0] = 1.0f;
	pp->object.scale[1] = 1.0f;
	pp->object.scale[2] = 1.0f;
	pp->object.enemy_id = -1;
	pp->object.team = -1;
	pp->type = -1;
	pp->object_bad = FALSE;
	g_clear_pointer(&pp->name, g_free);
	g_clear_pointer(&pp->extra, g_free);
}

static void
prefab_start(
	GMarkupParseContext  *context,
	const gchar          *element,
	const gchar         **attribute_names,
	const gchar         **attribute_values,
	gpointer              user_data,
	GError              **error
){
	PrefabParse *pp;
	const GSList *stack;

	(void)attribute_names;
	(void)attribute_values;
	pp = (PrefabParse *)user_data;
	stack = g_markup_parse_context_get_element_stack(context);
	g_string_truncate(pp->text, 0);

	/* the root must be the prefab */
	if (stack->next == NULL) {
		if (strcmp(element, "locationPrefab") != 0) {
			g_set_error(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
			            "the root element is <%s>, not <locationPrefab>", element);
			return;
		}
		pp->have_root = TRUE;
		return;
	}
	if (strcmp(element, "object") == 0 && stack->next->next == NULL) {
		pp->in_object = TRUE;
		object_reset(pp);
	}
}

/* <extraData>: a JSON object with "EnemyId" and "TeamOverride" */
static void
read_extra(
	PrefabParse *pp
){
	g_autoptr(JsonParser) parser = NULL;
	JsonNode *root;
	JsonObject *obj;

	if (pp->extra == NULL)
		return;
	parser = json_parser_new();
	if (!json_parser_load_from_data(parser, pp->extra, -1, NULL))
		return;
	root = json_parser_get_root(parser);
	if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
		return;
	obj = json_node_get_object(root);
	if (json_object_has_member(obj, "EnemyId") &&
	    JSON_NODE_HOLDS_VALUE(json_object_get_member(obj, "EnemyId")))
		pp->object.enemy_id = (gint)json_object_get_int_member(obj, "EnemyId");
	if (json_object_has_member(obj, "TeamOverride") &&
	    JSON_NODE_HOLDS_VALUE(json_object_get_member(obj, "TeamOverride")))
		pp->object.team = (gint)json_object_get_int_member(obj, "TeamOverride");
}

/* the current object, checked and kept (or left out with a debug line) */
static void
finish_object(PrefabParse *pp)
{
	LfWodObject *o;
	const gchar *why;
	gfloat len;

	o = &pp->object;
	why = NULL;
	if (pp->object_bad)
		why = "a field does not read";
	else if (pp->type < 0)
		why = "it has no type";
	else if (pp->type > (gint)LF_WOD_OBJECT_BLOCK)
		why = "its type is not 0 .. 5";
	else if (pp->name == NULL || g_strstrip(pp->name)[0] == '\0')
		why = "it has no name";

	if (why == NULL) {
		o->kind = (LfWodObjectKind)pp->type;
		o->name = g_intern_string(pp->name);
		switch (o->kind) {
		case LF_WOD_OBJECT_MODEL:
			if (!parse_int(pp->name, &o->record_a) || o->record_a <= 0)
				why = "a model needs a model id";
			break;
		case LF_WOD_OBJECT_BILLBOARD:
		case LF_WOD_OBJECT_EDITOR:
			if (!parse_flat_name(pp->name, &o->record_a, &o->record_b))
				why = "a flat needs archive.record";
			break;
		default:
			break;
		}
	}
	if (why != NULL) {
		g_debug("wod-locations: %s: object %d (%s) left out: %s", pp->prefab, o->object_id,
		        pp->name != NULL ? pp->name : "?", why);
		pp->skipped++;
		return;
	}

	/* Unity normalises rotations; a zero quaternion is the identity */
	len = sqrtf(o->rotation[0] * o->rotation[0] + o->rotation[1] * o->rotation[1] +
	            o->rotation[2] * o->rotation[2] + o->rotation[3] * o->rotation[3]);
	if (len < 1e-6f) {
		o->rotation[0] = o->rotation[1] = o->rotation[2] = 0.0f;
		o->rotation[3] = 1.0f;
	} else {
		o->rotation[0] /= len;
		o->rotation[1] /= len;
		o->rotation[2] /= len;
		o->rotation[3] /= len;
	}
	read_extra(pp);
	g_array_append_val(pp->objects, *o);
}

static void
prefab_end(
	GMarkupParseContext  *context,
	const gchar          *element,
	gpointer              user_data,
	GError              **error
){
	static const gchar *const floats[] = {
		"posX", "posY", "posZ", "scaleX", "scaleY", "scaleZ", "rotX", "rotY", "rotZ", "rotW"
	};
	PrefabParse *pp;
	const GSList *stack;
	guint depth;
	guint i;

	(void)error;
	pp = (PrefabParse *)user_data;
	stack = g_markup_parse_context_get_element_stack(context);
	depth = g_slist_length((GSList *)stack);

	/* <width> and <height> directly under the root */
	if (depth == 2) {
		if (strcmp(element, "width") == 0 && !parse_int(pp->text->str, &pp->width))
			pp->width = -1;
		else if (strcmp(element, "height") == 0 && !parse_int(pp->text->str, &pp->height))
			pp->height = -1;
		else if (strcmp(element, "object") == 0 && pp->in_object) {
			finish_object(pp);
			pp->in_object = FALSE;
		}
		g_string_truncate(pp->text, 0);
		return;
	}
	if (depth != 3 || !pp->in_object) {
		g_string_truncate(pp->text, 0);
		return;
	}

	/* the object's fields */
	if (strcmp(element, "type") == 0) {
		if (!parse_int(pp->text->str, &pp->type))
			pp->object_bad = TRUE;
	} else if (strcmp(element, "objectID") == 0) {
		if (!parse_int(pp->text->str, &pp->object.object_id))
			pp->object_bad = TRUE;
	} else if (strcmp(element, "name") == 0) {
		g_free(pp->name);
		pp->name = g_strdup(pp->text->str);
	} else if (strcmp(element, "extraData") == 0) {
		g_free(pp->extra);
		pp->extra = g_strdup(pp->text->str);
	} else if (strcmp(element, "groundPlane") == 0) {
		g_autofree gchar *v = NULL;

		v = g_strstrip(g_strdup(pp->text->str));
		pp->object.ground_plane = g_ascii_strcasecmp(v, "true") == 0 || strcmp(v, "1") == 0;
	} else {
		for (i = 0; i < G_N_ELEMENTS(floats); i++) {
			gfloat v;

			if (strcmp(element, floats[i]) != 0)
				continue;
			if (!parse_float(pp->text->str, &v)) {
				pp->object_bad = TRUE;
				break;
			}
			if (i < 3)
				pp->object.position[i] = v;
			else if (i < 6)
				pp->object.scale[i - 3] = v;
			else
				pp->object.rotation[i - 6] = v;   /* x, y, z, w */
			break;
		}
	}
	g_string_truncate(pp->text, 0);
}

static void
prefab_text(
	GMarkupParseContext  *context,
	const gchar          *text,
	gsize                 text_len,
	gpointer              user_data,
	GError              **error
){
	PrefabParse *pp;

	(void)context;
	(void)error;
	pp = (PrefabParse *)user_data;
	g_string_append_len(pp->text, text, (gssize)text_len);
}

/* a UTF-8 byte order mark, which Windows editors write */
static const gchar *
skip_bom(
	const gchar *text,
	gsize       *length
){
	if (*length >= 3 && (guchar)text[0] == 0xef && (guchar)text[1] == 0xbb && (guchar)text[2] == 0xbf) {
		*length -= 3;
		return text + 3;
	}
	return text;
}

gboolean
lf_wod_locations_add_prefab(
	LfWodLocations  *self,
	const gchar     *name,
	const gchar     *xml,
	gssize           length,
	GError         **error
){
	static const GMarkupParser parser = { prefab_start, prefab_end, prefab_text, NULL, NULL };
	g_autoptr(GMarkupParseContext) context = NULL;
	g_autoptr(GError) failure = NULL;
	PrefabParse pp;
	Prefab *prefab;
	gsize n;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(xml != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	n = length < 0 ? strlen(xml) : (gsize)length;
	xml = skip_bom(xml, &n);

	memset(&pp, 0, sizeof(pp));
	pp.prefab = name;
	pp.width = -1;
	pp.height = -1;
	pp.text = g_string_new(NULL);
	pp.objects = g_array_new(FALSE, FALSE, sizeof(LfWodObject));
	object_reset(&pp);

	context = g_markup_parse_context_new(&parser, G_MARKUP_TREAT_CDATA_AS_TEXT, &pp, NULL);
	if (!g_markup_parse_context_parse(context, xml, (gssize)n, &failure) ||
	    !g_markup_parse_context_end_parse(context, &failure)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "location prefab %s: %s", name,
		            failure->message);
		goto fail;
	}
	if (!pp.have_root) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "location prefab %s: no <locationPrefab> element", name);
		goto fail;
	}
	if (pp.width < 0 || pp.height < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "location prefab %s: <width> and <height> must be whole numbers 0 or more", name);
		goto fail;
	}

	/* kept; a later prefab of the same name replaces it */
	prefab = g_new0(Prefab, 1);
	prefab->name = g_strdup(name);
	prefab->width = pp.width;
	prefab->height = pp.height;
	prefab->objects = pp.objects;
	g_hash_table_replace(self->prefabs, g_ascii_strdown(name, -1), prefab);
	self->skipped_objects += pp.skipped;
	/* unresolved placements are counted again when the index sorts */
	self->sorted = FALSE;
	g_string_free(pp.text, TRUE);
	g_free(pp.name);
	g_free(pp.extra);
	return TRUE;

fail:
	g_array_unref(pp.objects);
	g_string_free(pp.text, TRUE);
	g_free(pp.name);
	g_free(pp.extra);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* placement lists (CSV)                                              */
/* ------------------------------------------------------------------ */

/* the columns a list may have */
enum {
	COL_NAME,
	COL_TYPE,
	COL_PREFAB,
	COL_ROT,
	COL_WORLD_X,
	COL_WORLD_Y,
	COL_TERRAIN_X,
	COL_TERRAIN_Y,
	COL_SCALE,
	COL_SINK,
	COL_CLIMATE,
	COL_ALTITUDE,
	N_COLS
};

static const gchar *const col_names[N_COLS] = {
	"name", "type", "prefab", "rotyaxis", "worldx", "worldy", "terrainx", "terrainy",
	"scale", "sink", "climate", "altitude"
};

/* the first N_COLS - 5 columns are required */
#define N_REQUIRED (COL_TERRAIN_Y + 1)

/* one CSV line split on commas; a field may be double-quoted */
static GPtrArray *
split_line(const gchar *line)
{
	GPtrArray *fields;
	GString *cur;
	gboolean quoted;
	const gchar *p;

	fields = g_ptr_array_new_with_free_func(g_free);
	cur = g_string_new(NULL);
	quoted = FALSE;
	for (p = line; *p != '\0'; p++) {
		if (quoted) {
			if (*p == '"' && p[1] == '"') {
				g_string_append_c(cur, '"');
				p++;
			} else if (*p == '"') {
				quoted = FALSE;
			} else {
				g_string_append_c(cur, *p);
			}
		} else if (*p == '"') {
			quoted = TRUE;
		} else if (*p == ',') {
			g_ptr_array_add(fields, g_strstrip(g_string_free(cur, FALSE)));
			cur = g_string_new(NULL);
		} else {
			g_string_append_c(cur, *p);
		}
	}
	g_ptr_array_add(fields, g_strstrip(g_string_free(cur, FALSE)));
	return fields;
}

static const gchar *
field(
	GPtrArray  *fields,
	const gint *cols,
	guint       col
){
	if (cols[col] < 0 || (guint)cols[col] >= fields->len)
		return NULL;
	return (const gchar *)g_ptr_array_index(fields, cols[col]);
}

static LfWodPlacementKind
kind_of_type(gint type)
{
	switch (type) {
	case 1:
		return LF_WOD_PLACEMENT_OVERLAPPING;
	case 2:
		return LF_WOD_PLACEMENT_PORT;
	case 3:
		return LF_WOD_PLACEMENT_BRIDGE;
	default:
		return LF_WOD_PLACEMENT_GROUND;
	}
}

/*
 * read_row:
 * One data row into @out; NULL when it reads, else why it does not.
 */
static const gchar *
read_row(
	GPtrArray       *fields,
	const gint      *cols,
	LfWodPlacement  *out
){
	const gchar *v;
	gint type;

	memset(out, 0, sizeof(*out));
	v = field(fields, cols, COL_NAME);
	if (v == NULL)
		return "no name";
	out->name = g_intern_string(v);
	v = field(fields, cols, COL_PREFAB);
	if (v == NULL || v[0] == '\0')
		return "no prefab";
	out->prefab = g_intern_string(v);
	if (!parse_int(field(fields, cols, COL_TYPE), &type))
		return "the type does not read";
	out->csv_type = type;
	out->kind = kind_of_type(type);
	if (!parse_int(field(fields, cols, COL_WORLD_X), &out->map_x) ||
	    !parse_int(field(fields, cols, COL_WORLD_Y), &out->map_y))
		return "worldX / worldY do not read";
	if (out->map_x < 0 || out->map_x >= MAP_WIDTH || out->map_y < 0 || out->map_y >= MAP_HEIGHT)
		return "the map pixel is outside the world map";
	if (!parse_int(field(fields, cols, COL_TERRAIN_X), &out->terrain_x) ||
	    !parse_int(field(fields, cols, COL_TERRAIN_Y), &out->terrain_y))
		return "terrainX / terrainY do not read";
	/* heightmap samples: 128 is the pixel's east (north) edge */
	if (out->terrain_x < 0 || out->terrain_x > TDIM || out->terrain_y < 0 || out->terrain_y > TDIM)
		return "the terrain position is outside 0 .. 128";

	/* optional columns: empty means the default */
	out->rotation = 0.0f;
	v = field(fields, cols, COL_ROT);
	if (v != NULL && v[0] != '\0' && !parse_float(v, &out->rotation))
		return "rotYaxis does not read";
	out->scale = 1.0f;
	v = field(fields, cols, COL_SCALE);
	if (v != NULL && v[0] != '\0' && (!parse_float(v, &out->scale) || out->scale <= 0.0f))
		return "the scale is not a positive number";
	out->sink = 0.0f;
	v = field(fields, cols, COL_SINK);
	if (v != NULL && v[0] != '\0' && !parse_float(v, &out->sink))
		return "the sink does not read";
	out->altitude = NAN;
	v = field(fields, cols, COL_ALTITUDE);
	if (v != NULL && v[0] != '\0' && !parse_float(v, &out->altitude))
		return "the altitude does not read";
	out->climate = -1;
	v = field(fields, cols, COL_CLIMATE);
	if (v != NULL && v[0] != '\0') {
		gfloat c;

		if (!parse_float(v, &c))
			return "the climate does not read";
		out->climate = (gint)c;
	}
	return NULL;
}

gboolean
lf_wod_locations_add_placements(
	LfWodLocations  *self,
	const gchar     *source,
	const gchar     *csv,
	gssize           length,
	guint           *out_rows,
	GError         **error
){
	g_autofree gchar *copy = NULL;
	g_auto(GStrv) lines = NULL;
	g_autoptr(GPtrArray) header = NULL;
	const gchar *interned;
	gint cols[N_COLS];
	gsize n;
	guint rows;
	guint i;
	guint c;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), FALSE);
	g_return_val_if_fail(csv != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (out_rows != NULL)
		*out_rows = 0;
	if (source == NULL)
		source = "(list)";
	n = length < 0 ? strlen(csv) : (gsize)length;
	csv = skip_bom(csv, &n);
	copy = g_strndup(csv, n);
	lines = g_strsplit(copy, "\n", -1);
	if (lines[0] == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "placement list %s is empty", source);
		return FALSE;
	}

	/* the header names the columns */
	g_strchomp(lines[0]);
	header = split_line(lines[0]);
	for (c = 0; c < N_COLS; c++)
		cols[c] = -1;
	for (i = 0; i < header->len; i++) {
		for (c = 0; c < N_COLS; c++) {
			if (g_ascii_strcasecmp((const gchar *)g_ptr_array_index(header, i), col_names[c]) == 0 &&
			    cols[c] < 0)
				cols[c] = (gint)i;
		}
	}
	for (c = 0; c < N_REQUIRED; c++) {
		if (c == COL_ROT)
			continue;
		if (cols[c] < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "placement list %s: the header has no %s column", source, col_names[c]);
			return FALSE;
		}
	}

	interned = g_intern_string(source);
	rows = 0;
	for (i = 1; lines[i] != NULL; i++) {
		g_autoptr(GPtrArray) fields = NULL;
		const gchar *why;
		Entry e;

		g_strchomp(lines[i]);
		if (lines[i][0] == '\0')
			continue;
		fields = split_line(lines[i]);
		why = read_row(fields, cols, &e.p);
		if (why != NULL) {
			g_debug("wod-locations: %s line %u skipped: %s", source, i + 1, why);
			self->skipped++;
			continue;
		}
		e.p.source = interned;
		e.key = pixel_key(e.p.map_x, e.p.map_y);
		e.seq = self->entries->len + self->placements->len;
		g_array_append_val(self->entries, e);
		rows++;
	}
	self->lists++;
	self->sorted = FALSE;
	if (out_rows != NULL)
		*out_rows = rows;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* the index                                                          */
/* ------------------------------------------------------------------ */

static gint
entry_compare(
	gconstpointer a,
	gconstpointer b
){
	const Entry *x;
	const Entry *y;

	x = (const Entry *)a;
	y = (const Entry *)b;
	if (x->key != y->key)
		return x->key < y->key ? -1 : 1;
	if (x->seq != y->seq)
		return x->seq < y->seq ? -1 : 1;
	return 0;
}

/*
 * ensure_sorted:
 * Merges the rows read since the last query into the sorted arrays and
 * counts the pixels and the unresolved prefabs again.
 */
static void
ensure_sorted(LfWodLocations *self)
{
	g_autoptr(GArray) all = NULL;
	guint last;
	guint i;

	if (self->sorted)
		return;

	all = g_array_sized_new(FALSE, FALSE, sizeof(Entry), self->placements->len + self->entries->len);
	for (i = 0; i < self->placements->len; i++) {
		Entry e;

		e.p = g_array_index(self->placements, LfWodPlacement, i);
		e.key = g_array_index(self->keys, guint, i);
		e.seq = i;
		g_array_append_val(all, e);
	}
	/* new rows come after every older one */
	for (i = 0; i < self->entries->len; i++) {
		Entry e;

		e = g_array_index(self->entries, Entry, i);
		e.seq = self->placements->len + i;
		g_array_append_val(all, e);
	}
	g_array_set_size(self->entries, 0);
	g_array_sort(all, entry_compare);

	g_array_set_size(self->placements, 0);
	g_array_set_size(self->keys, 0);
	self->pixels = 0;
	self->unresolved = 0;
	last = G_MAXUINT;
	for (i = 0; i < all->len; i++) {
		Entry *e;

		e = &g_array_index(all, Entry, i);
		g_array_append_val(self->placements, e->p);
		g_array_append_val(self->keys, e->key);
		if (e->key != last)
			self->pixels++;
		last = e->key;
		if (find_prefab(self, e->p.prefab) == NULL)
			self->unresolved++;
	}
	self->sorted = TRUE;
}

guint
lf_wod_locations_get_prefab_count(LfWodLocations *self)
{
	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0);
	return g_hash_table_size(self->prefabs);
}

guint
lf_wod_locations_get_placement_count(LfWodLocations *self)
{
	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0);
	ensure_sorted(self);
	return self->placements->len;
}

guint
lf_wod_locations_get_list_count(LfWodLocations *self)
{
	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0);
	return self->lists;
}

guint
lf_wod_locations_get_skipped_count(LfWodLocations *self)
{
	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0);
	return self->skipped;
}

guint
lf_wod_locations_get_unresolved_count(LfWodLocations *self)
{
	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0);
	ensure_sorted(self);
	return self->unresolved;
}

guint
lf_wod_locations_get_pixel_count(LfWodLocations *self)
{
	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0);
	ensure_sorted(self);
	return self->pixels;
}

guint
lf_wod_locations_get_object_count(
	LfWodLocations  *self,
	LfWodObjectKind  kind
){
	GHashTableIter iter;
	gpointer value;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0);

	n = 0;
	g_hash_table_iter_init(&iter, self->prefabs);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Prefab *p;

		p = (Prefab *)value;
		for (i = 0; i < p->objects->len; i++) {
			if (g_array_index(p->objects, LfWodObject, i).kind == kind)
				n++;
		}
	}
	return n;
}

guint
lf_wod_locations_get_skipped_object_count(LfWodLocations *self)
{
	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0);
	return self->skipped_objects;
}

const LfWodObject *
lf_wod_locations_get_prefab(
	LfWodLocations *self,
	const gchar    *name,
	gint           *out_width,
	gint           *out_height,
	guint          *out_n_objects
){
	Prefab *p;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);
	g_return_val_if_fail(out_n_objects != NULL, NULL);

	*out_n_objects = 0;
	p = find_prefab(self, name);
	if (p == NULL)
		return NULL;
	if (out_width != NULL)
		*out_width = p->width;
	if (out_height != NULL)
		*out_height = p->height;
	*out_n_objects = p->objects->len;
	return (const LfWodObject *)p->objects->data;
}

/* the first index of @key and the count of rows with it */
static guint
pixel_range(
	LfWodLocations *self,
	guint           key,
	guint          *out_n
){
	const guint *keys;
	guint lo;
	guint hi;
	guint start;

	keys = (const guint *)self->keys->data;
	lo = 0;
	hi = self->keys->len;
	while (lo < hi) {
		guint mid;

		mid = lo + (hi - lo) / 2;
		if (keys[mid] < key)
			lo = mid + 1;
		else
			hi = mid;
	}
	start = lo;
	while (lo < self->keys->len && keys[lo] == key)
		lo++;
	*out_n = lo - start;
	return start;
}

const LfWodPlacement *
lf_wod_locations_get_placements(
	LfWodLocations *self,
	gint            map_x,
	gint            map_y,
	guint          *out_n
){
	guint start;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), NULL);
	g_return_val_if_fail(out_n != NULL, NULL);

	*out_n = 0;
	if (map_x < 0 || map_x >= MAP_WIDTH || map_y < 0 || map_y >= MAP_HEIGHT)
		return NULL;
	ensure_sorted(self);
	start = pixel_range(self, pixel_key(map_x, map_y), out_n);
	if (*out_n == 0)
		return NULL;
	return &g_array_index(self->placements, LfWodPlacement, start);
}

const LfWodPlacement *
lf_wod_locations_get_all_placements(
	LfWodLocations *self,
	guint          *out_n
){
	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), NULL);
	g_return_val_if_fail(out_n != NULL, NULL);

	ensure_sorted(self);
	*out_n = self->placements->len;
	if (self->placements->len == 0)
		return NULL;
	return (const LfWodPlacement *)self->placements->data;
}

static gint
compare_names(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

gchar **
lf_wod_locations_list_prefabs(LfWodLocations *self)
{
	GHashTableIter iter;
	gpointer value;
	GPtrArray *names;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), NULL);

	names = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->prefabs);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		g_ptr_array_add(names, g_strdup(((Prefab *)value)->name));
	g_ptr_array_sort(names, compare_names);
	g_ptr_array_add(names, NULL);
	return (gchar **)g_ptr_array_free(names, FALSE);
}

/* ------------------------------------------------------------------ */
/* loading from bundles                                               */
/* ------------------------------------------------------------------ */

/* the file name part of a VFS path */
static const gchar *
basename_of(const gchar *path)
{
	const gchar *slash;

	slash = strrchr(path, '/');
	return slash != NULL ? slash + 1 : path;
}

/* @text (BOM and leading blanks skipped) starts with @prefix, any case */
static gboolean
starts_with(
	const gchar *text,
	gsize        n,
	const gchar *prefix
){
	gsize k;

	text = skip_bom(text, &n);
	while (n > 0 && g_ascii_isspace(*text)) {
		text++;
		n--;
	}
	k = strlen(prefix);
	return n >= k && g_ascii_strncasecmp(text, prefix, k) == 0;
}

guint
lf_wod_locations_load_dfmod(
	LfWodLocations  *self,
	LfDfmod         *mod,
	GError         **error
){
	GPtrArray *assets;
	guint read;
	guint i;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0);
	g_return_val_if_fail(LF_IS_DFMOD(mod), 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	assets = lf_dfmod_get_assets(mod);
	read = 0;
	for (i = 0; i < assets->len; i++) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(GError) failure = NULL;
		LfDfmodAsset *asset;
		const gchar *path;
		const gchar *data;
		gboolean csv;
		gsize n;

		asset = (LfDfmodAsset *)g_ptr_array_index(assets, i);
		if (lf_dfmod_asset_get_kind(asset) != LF_DFMOD_ASSET_TEXT)
			continue;
		path = lf_dfmod_asset_get_vfs_path(asset);
		if (path == NULL)
			continue;
		/* placement lists sit in Text/, location prefabs at the root */
		csv = g_str_has_prefix(path, "Text/") && g_str_has_suffix(path, ".csv");
		if (!csv && (strchr(path, '/') != NULL || !g_str_has_suffix(path, ".txt")))
			continue;

		bytes = lf_dfmod_load_bytes(mod, asset, &failure);
		if (bytes == NULL) {
			g_message("wod-locations: %s: %s does not read: %s", lf_dfmod_get_name(mod), path,
			          failure->message);
			continue;
		}
		data = (const gchar *)g_bytes_get_data(bytes, &n);
		if (data == NULL)
			continue;

		if (csv) {
			if (!starts_with(data, n, "name,type,prefab"))
				continue;
			if (!lf_wod_locations_add_placements(self, basename_of(path), data, (gssize)n, NULL,
			                                     &failure)) {
				g_message("wod-locations: %s: %s", lf_dfmod_get_name(mod), failure->message);
				continue;
			}
		} else {
			g_autofree gchar *name = NULL;
			const gchar *base;

			if (!starts_with(data, n, "<locationPrefab"))
				continue;
			base = basename_of(path);
			name = g_strndup(base, strlen(base) - 4);
			if (!lf_wod_locations_add_prefab(self, name, data, (gssize)n, &failure)) {
				g_message("wod-locations: %s: %s", lf_dfmod_get_name(mod), failure->message);
				continue;
			}
		}
		read++;
	}
	return read;
}

LfWodLocations *
lf_wod_locations_get_for_vfs(LfVfs *vfs)
{
	g_autoptr(GPtrArray) sources = NULL;
	g_autoptr(LfWodLocations) index = NULL;
	LfWodLocations *cached;
	gint64 start;
	guint overlays;
	guint mods;
	guint i;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);

	/* cached until a bundle is mounted or unmounted */
	overlays = lf_vfs_get_overlay_count(vfs);
	cached = (LfWodLocations *)g_object_get_data(G_OBJECT(vfs), VFS_KEY);
	if (cached != NULL &&
	    GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(vfs), VFS_OVERLAYS_KEY)) == overlays + 1) {
		if (lf_wod_locations_get_prefab_count(cached) == 0 &&
		    lf_wod_locations_get_placement_count(cached) == 0)
			return NULL;
		return cached;
	}

	start = g_get_monotonic_time();
	index = lf_wod_locations_new();
	sources = lf_vfs_get_sources(vfs);
	mods = 0;
	/* the bundle that wins is listed first: read it last */
	for (i = sources->len; i > 0; i--) {
		GObject *source;

		source = (GObject *)g_ptr_array_index(sources, i - 1);
		if (!LF_IS_DFMOD(source))
			continue;
		if (lf_wod_locations_load_dfmod(index, LF_DFMOD(source), NULL) > 0)
			mods++;
	}
	/* sorted now, so the terrain workers only ever read it */
	ensure_sorted(index);
	if (index->placements->len > 0 || g_hash_table_size(index->prefabs) > 0)
		g_message("wod-locations: %u location prefab(s), %u placement(s) in %u map pixel(s) "
		          "from %u list(s) of %u bundle(s); %u row(s) skipped, %u placement(s) without "
		          "a prefab; %.2f s",
		          g_hash_table_size(index->prefabs), index->placements->len, index->pixels,
		          index->lists, mods, index->skipped, index->unresolved,
		          (gdouble)(g_get_monotonic_time() - start) / 1e6);

	g_object_set_data_full(G_OBJECT(vfs), VFS_KEY, g_object_ref(index), g_object_unref);
	g_object_set_data(G_OBJECT(vfs), VFS_OVERLAYS_KEY, GUINT_TO_POINTER(overlays + 1));
	if (index->placements->len == 0 && g_hash_table_size(index->prefabs) == 0)
		return NULL;
	return index;
}

/* ------------------------------------------------------------------ */
/* geometry                                                           */
/* ------------------------------------------------------------------ */

/* element (row, col) of a column-major matrix */
#define M(t, row, col) ((t)->m[(col) * 4 + (row)])

/* Matrix4x4.TRS(position, rotation, scale) of a quaternion, Unity space */
static void
trs_quat(
	const gfloat *position,
	const gfloat *q,
	const gfloat *scale,
	LfTransform  *out
){
	gfloat x;
	gfloat y;
	gfloat z;
	gfloat w;
	guint col;
	guint row;

	x = q[0];
	y = q[1];
	z = q[2];
	w = q[3];
	lf_transform_identity(out);
	M(out, 0, 0) = 1.0f - 2.0f * (y * y + z * z);
	M(out, 0, 1) = 2.0f * (x * y - z * w);
	M(out, 0, 2) = 2.0f * (x * z + y * w);
	M(out, 1, 0) = 2.0f * (x * y + z * w);
	M(out, 1, 1) = 1.0f - 2.0f * (x * x + z * z);
	M(out, 1, 2) = 2.0f * (y * z - x * w);
	M(out, 2, 0) = 2.0f * (x * z - y * w);
	M(out, 2, 1) = 2.0f * (y * z + x * w);
	M(out, 2, 2) = 1.0f - 2.0f * (x * x + y * y);
	for (col = 0; col < 3; col++)
		for (row = 0; row < 3; row++)
			M(out, row, col) *= scale[col];
	M(out, 0, 3) = position[0];
	M(out, 1, 3) = position[1];
	M(out, 2, 3) = position[2];
}

void
lf_wod_locations_placement_matrix(
	const LfWodPlacement *placement,
	gfloat                ground,
	LfTransform          *out_unity
){
	gfloat position[3];
	gfloat euler[3];
	gfloat scale[3];

	g_return_if_fail(placement != NULL);
	g_return_if_fail(out_unity != NULL);

	/* tile corners at whole tiles; Unity Z runs north like terrainY */
	position[0] = (gfloat)placement->terrain_x * LF_TERRAIN_TILE_SIZE;
	position[1] = ground - placement->sink;
	position[2] = (gfloat)placement->terrain_y * LF_TERRAIN_TILE_SIZE;
	euler[0] = 0.0f;
	euler[1] = placement->rotation;
	euler[2] = 0.0f;
	scale[0] = scale[1] = scale[2] = placement->scale;
	lf_transform_unity_trs(position, euler, scale, out_unity);
}

/*
 * footprint:
 * The placement's footprint in tiles (heightmap samples) as the box
 * around its turned, scaled width x height rectangle.
 */
static void
footprint(
	const LfWodPlacement *p,
	const Prefab         *prefab,
	gfloat               *x0,
	gfloat               *x1,
	gfloat               *y0,
	gfloat               *y1
){
	gfloat hw;
	gfloat hh;
	gfloat c;
	gfloat s;
	gfloat ex;
	gfloat ey;

	hw = (gfloat)prefab->width * 0.5f * p->scale;
	hh = (gfloat)prefab->height * 0.5f * p->scale;
	c = fabsf(cosf(p->rotation * (gfloat)G_PI / 180.0f));
	s = fabsf(sinf(p->rotation * (gfloat)G_PI / 180.0f));
	ex = c * hw + s * hh;
	ey = s * hw + c * hh;
	*x0 = (gfloat)p->terrain_x - ex;
	*x1 = (gfloat)p->terrain_x + ex;
	*y0 = (gfloat)p->terrain_y - ey;
	*y1 = (gfloat)p->terrain_y + ey;
}

/*
 * stands:
 * Whether a placement is built beside the pixel's classic location
 * (@rect in tiles, NULL without one): ports and bridges always (they
 * are laid out beside towns), rocks unless their centre is inside the
 * town, ground locations unless their footprint touches it.
 */
static gboolean
stands(
	const LfWodPlacement *p,
	const Prefab         *prefab,
	const LfTerrainRect  *rect
){
	gfloat x0;
	gfloat x1;
	gfloat y0;
	gfloat y1;

	if (rect == NULL || rect->x_max <= rect->x_min || rect->y_max <= rect->y_min)
		return TRUE;
	switch (p->kind) {
	case LF_WOD_PLACEMENT_PORT:
	case LF_WOD_PLACEMENT_BRIDGE:
		return TRUE;
	case LF_WOD_PLACEMENT_OVERLAPPING:
		return !((gfloat)p->terrain_x >= rect->x_min && (gfloat)p->terrain_x <= rect->x_max &&
		         (gfloat)p->terrain_y >= rect->y_min && (gfloat)p->terrain_y <= rect->y_max);
	default:
		footprint(p, prefab, &x0, &x1, &y0, &y1);
		return x1 < rect->x_min || x0 > rect->x_max || y1 < rect->y_min || y0 > rect->y_max;
	}
}

/* ------------------------------------------------------------------ */
/* librefall's roads (the pack-gaps unit)                             */
/* ------------------------------------------------------------------ */

guint8 *
lf_wod_locations_road_ribbon(
	LfRoadNetwork *roads,
	gint           map_x,
	gint           map_y
){
	g_autofree guint8 *ground = NULL;
	guint8 *tilemap;
	guint painted;

	if (roads == NULL)
		return NULL;
	/* Basic Roads' painter on bare grass: every tile it paves is the
	 * ribbon, whatever the real ground (a track skips only water, where
	 * no ground placement stands) */
	ground = g_malloc((gsize)LF_TERRAIN_TILE_DATA_DIM * LF_TERRAIN_TILE_DATA_DIM);
	memset(ground, LF_TERRAIN_TILE_GRASS, (gsize)LF_TERRAIN_TILE_DATA_DIM * LF_TERRAIN_TILE_DATA_DIM);
	tilemap = g_new0(guint8, (gsize)TDIM * TDIM);
	painted = lf_road_network_paint(roads, map_x, map_y, ground, tilemap, FALSE, 0.0f, 0.0f, 0.0f, 0.0f);
	if (painted == 0) {
		g_free(tilemap);
		return NULL;
	}
	return tilemap;
}

/* whether the box, grown by @margin tiles, touches the ribbon */
static gboolean
touches_ribbon(
	const guint8 *ribbon,
	gfloat        x0,
	gfloat        x1,
	gfloat        y0,
	gfloat        y1,
	gint          margin
){
	gint ix0;
	gint ix1;
	gint iy0;
	gint iy1;
	gint x;
	gint y;

	ix0 = MAX((gint)floorf(x0) - margin, 0);
	ix1 = MIN((gint)ceilf(x1) + margin, TDIM - 1);
	iy0 = MAX((gint)floorf(y0) - margin, 0);
	iy1 = MIN((gint)ceilf(y1) + margin, TDIM - 1);
	for (y = iy0; y <= iy1; y++)
		for (x = ix0; x <= ix1; x++)
			if (ribbon[y * TDIM + x] != 0)
				return TRUE;
	return FALSE;
}

/* the box a placement keeps off the roads: a ground location's
 * footprint with the margin (a camp is not pitched on the verge), a
 * rock's footprint (its prefab's width and height too) as it is */
static gboolean
placement_on_ribbon(
	const LfWodPlacement *p,
	const Prefab         *prefab,
	const guint8         *ribbon
){
	gfloat x0;
	gfloat x1;
	gfloat y0;
	gfloat y1;

	footprint(p, prefab, &x0, &x1, &y0, &y1);
	return touches_ribbon(ribbon, x0, x1, y0, y1,
	                      p->kind == LF_WOD_PLACEMENT_GROUND ? LF_WOD_LOCATIONS_ROAD_MARGIN : 0);
}

/* whether a moved placement still fits its pixel: a ground location
 * with its flattening band inside, a rock with its centre */
static gboolean
fits_pixel(
	const LfWodPlacement *p,
	const Prefab         *prefab
){
	gfloat x0;
	gfloat x1;
	gfloat y0;
	gfloat y1;

	if (p->kind != LF_WOD_PLACEMENT_GROUND)
		return p->terrain_x >= 0 && p->terrain_x < TDIM && p->terrain_y >= 0 && p->terrain_y < TDIM;
	footprint(p, prefab, &x0, &x1, &y0, &y1);
	return (gint)floorf(x0) - LF_WOD_LOCATIONS_FLATTEN_BAND >= 1 &&
	       (gint)floorf(y0) - LF_WOD_LOCATIONS_FLATTEN_BAND >= 1 &&
	       (gint)ceilf(x1) + LF_WOD_LOCATIONS_FLATTEN_BAND <= HDIM - 2 &&
	       (gint)ceilf(y1) + LF_WOD_LOCATIONS_FLATTEN_BAND <= HDIM - 2;
}

LfWodRoadFit
lf_wod_locations_fit_roads(
	LfWodLocations       *self,
	const LfWodPlacement *placement,
	const guint8         *ribbon,
	const LfTerrainRect  *classic_rect,
	LfWodPlacement       *out
){
	/* east, west, north, south, then the diagonals: a fixed order, so
	 * every caller finds the same spot */
	static const gint dirs[8][2] = {
		{ 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { -1, 1 }, { 1, -1 }, { -1, -1 }
	};
	const Prefab *prefab;
	guint d;
	guint k;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), LF_WOD_ROAD_CLEAR);
	g_return_val_if_fail(placement != NULL, LF_WOD_ROAD_CLEAR);
	g_return_val_if_fail(out != NULL, LF_WOD_ROAD_CLEAR);

	*out = *placement;
	if (ribbon == NULL ||
	    (placement->kind != LF_WOD_PLACEMENT_GROUND && placement->kind != LF_WOD_PLACEMENT_OVERLAPPING))
		return LF_WOD_ROAD_CLEAR;
	prefab = find_prefab(self, placement->prefab);
	if (prefab == NULL || !placement_on_ribbon(placement, prefab, ribbon))
		return LF_WOD_ROAD_CLEAR;

	/* the nearest spot clear of the ribbon, in whole tiles */
	for (d = 1; d <= LF_WOD_LOCATIONS_ROAD_SHIFT; d++) {
		for (k = 0; k < G_N_ELEMENTS(dirs); k++) {
			LfWodPlacement moved;

			moved = *placement;
			moved.terrain_x = placement->terrain_x + dirs[k][0] * (gint)d;
			moved.terrain_y = placement->terrain_y + dirs[k][1] * (gint)d;
			if (!fits_pixel(&moved, prefab) || !stands(&moved, prefab, classic_rect) ||
			    placement_on_ribbon(&moved, prefab, ribbon))
				continue;
			*out = moved;
			return LF_WOD_ROAD_MOVED;
		}
	}
	return LF_WOD_ROAD_DROPPED;
}

/* the sample's classic location rectangle, or NULL */
static const LfTerrainRect *
sample_rect(
	LfTerrainSample *sample,
	LfTerrainRect   *rect
){
	return lf_terrain_sample_get_location_rect(sample, rect) ? rect : NULL;
}

/* metres of the deck under the water a harbour is dug to (normalized) */
#define HARBOUR_DEPTH (1.0f / LF_TERRAIN_MAX_HEIGHT)

/* metres over a pond's surface the ground may stand and still carry its
 * water (normalized): the water reaches into the bank's lowest cells, so
 * the shore is where the plane meets the ground, not a tile short of it */
#define POND_SHORE (4.0f / LF_TERRAIN_MAX_HEIGHT)

/* metres over a pond the bank is raised to where the ground around it
 * is lower than the water (normalized), and the samples from the basin
 * the bank's top spans (its outer side slopes down over the rest of the
 * band) */
#define POND_LEVEE      (0.5f / LF_TERRAIN_MAX_HEIGHT)
#define POND_LEVEE_RING (2)

/* whether sample (@x, @y) lies in the classic location's rectangle */
static gboolean
in_rect(
	const LfTerrainRect *rect,
	gint                 x,
	gint                 y
){
	return rect != NULL && rect->x_max > rect->x_min && (gfloat)x >= rect->x_min && (gfloat)x <= rect->x_max &&
	       (gfloat)y >= rect->y_min && (gfloat)y <= rect->y_max;
}

/* the band a basin dug @drop under the ground around it slopes over:
 * about one in two (a sample is 6.4 m) */
static gint
harbour_band(gfloat drop)
{
	gfloat metres;

	metres = MAX(drop, 0.0f) * LF_TERRAIN_MAX_HEIGHT * LF_TERRAIN_DEFAULT_SCALE;
	return CLAMP((gint)ceilf(metres / 3.2f), LF_WOD_LOCATIONS_FLATTEN_BAND, LF_WOD_LOCATIONS_HARBOUR_BAND);
}

/* ------------------------------------------------------------------ */
/* the docks' extent (the wod-docks unit)                             */
/* ------------------------------------------------------------------ */

void
lf_wod_locations_set_extent(
	LfWodLocations *self,
	const gchar    *prefab,
	gint            x0,
	gint            y0,
	gint            width,
	gint            height,
	const guint8   *mask
){
	Prefab *p;

	g_return_if_fail(LF_IS_WOD_LOCATIONS(self));
	g_return_if_fail(prefab != NULL);
	g_return_if_fail(width >= 0 && height >= 0);
	g_return_if_fail(mask != NULL || width * height == 0);

	p = find_prefab(self, prefab);
	if (p == NULL)
		return;
	g_clear_pointer(&p->ext_mask, g_free);
	p->ext_x0 = x0;
	p->ext_y0 = y0;
	p->ext_w = width;
	p->ext_h = height;
	if (width > 0 && height > 0)
		p->ext_mask = (guint8 *)g_memdup2(mask, (gsize)width * (gsize)height);
	else
		p->ext_w = p->ext_h = 0;
}

gboolean
lf_wod_locations_get_extent(
	LfWodLocations  *self,
	const gchar     *prefab,
	gint            *x0,
	gint            *y0,
	gint            *width,
	gint            *height
){
	Prefab *p;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), FALSE);
	g_return_val_if_fail(prefab != NULL, FALSE);

	p = find_prefab(self, prefab);
	if (p == NULL || p->ext_mask == NULL)
		return FALSE;
	if (x0 != NULL)
		*x0 = p->ext_x0;
	if (y0 != NULL)
		*y0 = p->ext_y0;
	if (width != NULL)
		*width = p->ext_w;
	if (height != NULL)
		*height = p->ext_h;
	return TRUE;
}

/*
 * measure_one:
 * The cells (Unity local tiles, x east and y north as the placement's
 * terrain tiles) the prefab's collision geometry covers seen from above:
 * each triangle's box, so the landing, the pier, its posts and the boats
 * moored to it all count.  Returns FALSE when it has none.
 */
static gboolean
measure_one(
	LfWodLocations *self,
	Prefab         *prefab,
	LfAssets       *assets,
	LfBlocksFile   *blocks
){
	g_autoptr(LfScene) scene = NULL;
	g_autofree guint8 *mask = NULL;
	LfTransform origin;
	const gfloat *v;
	gfloat lo[2];
	gfloat hi[2];
	guint n;
	guint t;
	gint x0;
	gint y0;
	gint w;
	gint h;

	scene = lf_scene_new(assets, NULL);
	lf_transform_identity(&origin);
	if (!lf_wod_locations_build_prefab(self, scene, blocks, prefab->name, &origin, NULL))
		return FALSE;
	v = lf_collision_geometry_get_vertices(lf_scene_get_collision_geometry(scene), &n);
	if (v == NULL || n < 9)
		return FALSE;

	/* the bounds first (engine Z is Unity -Z), then the cells */
	lo[0] = lo[1] = G_MAXFLOAT;
	hi[0] = hi[1] = -G_MAXFLOAT;
	for (t = 0; t + 2 < n; t += 3) {
		lo[0] = MIN(lo[0], v[t]);
		hi[0] = MAX(hi[0], v[t]);
		lo[1] = MIN(lo[1], -v[t + 2]);
		hi[1] = MAX(hi[1], -v[t + 2]);
	}
	x0 = (gint)floorf(lo[0] / LF_TERRAIN_TILE_SIZE);
	y0 = (gint)floorf(lo[1] / LF_TERRAIN_TILE_SIZE);
	w = (gint)floorf(hi[0] / LF_TERRAIN_TILE_SIZE) - x0 + 1;
	h = (gint)floorf(hi[1] / LF_TERRAIN_TILE_SIZE) - y0 + 1;
	/* a prefab larger than four map pixels is no dock: left to its footprint */
	if (w <= 0 || h <= 0 || w > 4 * TDIM || h > 4 * TDIM)
		return FALSE;
	mask = g_malloc0((gsize)w * (gsize)h);
	for (t = 0; t + 8 < n; t += 9) {
		gfloat tx0;
		gfloat tx1;
		gfloat ty0;
		gfloat ty1;
		gint cx;
		gint cy;

		tx0 = MIN(v[t], MIN(v[t + 3], v[t + 6]));
		tx1 = MAX(v[t], MAX(v[t + 3], v[t + 6]));
		ty0 = MIN(-v[t + 2], MIN(-v[t + 5], -v[t + 8]));
		ty1 = MAX(-v[t + 2], MAX(-v[t + 5], -v[t + 8]));
		for (cy = (gint)floorf(ty0 / LF_TERRAIN_TILE_SIZE); cy <= (gint)floorf(ty1 / LF_TERRAIN_TILE_SIZE); cy++)
			for (cx = (gint)floorf(tx0 / LF_TERRAIN_TILE_SIZE);
			     cx <= (gint)floorf(tx1 / LF_TERRAIN_TILE_SIZE); cx++)
				if (cx >= x0 && cy >= y0 && cx < x0 + w && cy < y0 + h)
					mask[(cy - y0) * w + (cx - x0)] = 1;
	}
	lf_wod_locations_set_extent(self, prefab->name, x0, y0, w, h, mask);
	return TRUE;
}

guint
lf_wod_locations_measure_docks(
	LfWodLocations *self,
	LfAssets       *assets,
	LfBlocksFile   *blocks
){
	g_autoptr(GHashTable) seen = NULL;
	gint64 start;
	guint measured;
	guint i;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0);
	g_return_val_if_fail(LF_IS_ASSETS(assets), 0);

	/* once per index: the terrain workers read the extents afterwards */
	g_mutex_lock(&self->measure_lock);
	if (self->measured) {
		g_mutex_unlock(&self->measure_lock);
		return 0;
	}
	ensure_sorted(self);
	start = g_get_monotonic_time();
	seen = g_hash_table_new(g_direct_hash, g_direct_equal);
	measured = 0;
	for (i = 0; i < self->placements->len; i++) {
		const LfWodPlacement *p;
		Prefab *prefab;

		p = &g_array_index(self->placements, LfWodPlacement, i);
		/* the docks and (the wod-bridges unit) the bridges: their spans
		 * run far past the footprint the lists give */
		if (p->kind != LF_WOD_PLACEMENT_PORT && p->kind != LF_WOD_PLACEMENT_BRIDGE)
			continue;
		prefab = find_prefab(self, p->prefab);
		if (prefab == NULL || g_hash_table_contains(seen, prefab))
			continue;
		g_hash_table_add(seen, prefab);
		if (measure_one(self, prefab, assets, blocks))
			measured++;
		else
			g_debug("wod-locations: %s has no geometry to measure; its footprint stands for it",
			        prefab->name);
		/* a bridge's parts (WOD_WoodenBridge_04's six WOD_WoodenBridge_01
		 * spans): measured too, so a part may be left out on its own
		 * (lf_wod_locations_get_span_parts()) */
		if (p->kind == LF_WOD_PLACEMENT_BRIDGE) {
			guint k;

			for (k = 0; k < prefab->objects->len; k++) {
				const LfWodObject *o;
				Prefab *part;

				o = &g_array_index(prefab->objects, LfWodObject, k);
				if (o->kind != LF_WOD_OBJECT_LOCATION)
					continue;
				part = find_prefab(self, o->name);
				if (part == NULL || part == prefab || g_hash_table_contains(seen, part))
					continue;
				g_hash_table_add(seen, part);
				if (measure_one(self, part, assets, blocks))
					measured++;
			}
		}
	}
	self->measured = TRUE;
	g_mutex_unlock(&self->measure_lock);
	g_message("wod-locations: %u dock and bridge prefab(s) measured in %.1f ms", measured,
	          (gdouble)(g_get_monotonic_time() - start) / 1000.0);
	return measured;
}

/* the parts of a bridge prefab along its span (see the header) */
static guint
span_parts(
	LfWodLocations *self,
	const Prefab   *prefab,
	gdouble        *a0,
	gdouble        *a1,
	guint          *index,
	guint           max
){
	guint n;
	guint k;

	n = 0;
	for (k = 0; k < prefab->objects->len && k < 32; k++) {
		const LfWodObject *o;
		const Prefab *part;

		o = &g_array_index(prefab->objects, LfWodObject, k);
		if (o->kind != LF_WOD_OBJECT_LOCATION)
			continue;
		part = find_prefab(self, o->name);
		/* only parts measured, unturned (about Y by under a degree) and
		 * unscaled along the span can be placed on it */
		if (part == NULL || part->ext_mask == NULL || fabsf(o->rotation[1]) > 0.01f ||
		    fabsf(o->rotation[0]) > 0.01f || fabsf(o->rotation[2]) > 0.01f || fabsf(o->scale[2] - 1.0f) > 0.01f)
			return 0;
		if (n >= max)
			return 0;
		a0[n] = (gdouble)o->position[2] / LF_TERRAIN_TILE_SIZE + (gdouble)part->ext_y0;
		a1[n] = (gdouble)o->position[2] / LF_TERRAIN_TILE_SIZE + (gdouble)(part->ext_y0 + part->ext_h);
		index[n] = k;
		n++;
	}
	return n;
}

guint
lf_wod_locations_get_span_parts(
	LfWodLocations *self,
	const gchar    *prefab,
	gdouble        *a0,
	gdouble        *a1,
	guint          *index,
	guint           max
){
	const Prefab *p;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0);
	g_return_val_if_fail(prefab != NULL, 0);
	g_return_val_if_fail(max == 0 || (a0 != NULL && a1 != NULL && index != NULL), 0);

	p = find_prefab(self, prefab);
	return p != NULL ? span_parts(self, p, a0, a1, index, max) : 0;
}

/* whether local cell (@cx, @cy) of @prefab's extent holds geometry */
static gboolean
extent_cell(
	const Prefab *prefab,
	gint          cx,
	gint          cy
){
	cx -= prefab->ext_x0;
	cy -= prefab->ext_y0;
	return cx >= 0 && cy >= 0 && cx < prefab->ext_w && cy < prefab->ext_h &&
	       prefab->ext_mask[cy * prefab->ext_w + cx] != 0;
}

/*
 * dock_covers:
 * Whether heightmap sample (@sx, @sy) of the dock's own pixel lies
 * under dock @p: in the footprint the lists give, or within half a tile
 * of a cell of its measured extent (the placement's turn and scale
 * undone: Unity's Y turn takes local (x, y) to (x cos + y sin,
 * -x sin + y cos)).
 */
static gboolean
dock_covers(
	const LfWodPlacement *p,
	const Prefab         *prefab,
	gfloat                sx,
	gfloat                sy
){
	gfloat x0;
	gfloat x1;
	gfloat y0;
	gfloat y1;
	gfloat c;
	gfloat s;
	gfloat wx;
	gfloat wy;
	gfloat lx;
	gfloat ly;
	gint ax;
	gint ay;

	footprint(p, prefab, &x0, &x1, &y0, &y1);
	if (sx >= x0 && sx <= x1 && sy >= y0 && sy <= y1)
		return TRUE;
	if (prefab->ext_mask == NULL || p->scale <= 0.0f)
		return FALSE;
	c = cosf(p->rotation * (gfloat)G_PI / 180.0f);
	s = sinf(p->rotation * (gfloat)G_PI / 180.0f);
	wx = (sx - (gfloat)p->terrain_x) / p->scale;
	wy = (sy - (gfloat)p->terrain_y) / p->scale;
	lx = wx * c - wy * s;
	ly = wx * s + wy * c;
	ax = (gint)floorf(lx - 0.5f);
	ay = (gint)floorf(ly - 0.5f);
	return extent_cell(prefab, ax, ay) || extent_cell(prefab, ax + 1, ay) ||
	       extent_cell(prefab, ax, ay + 1) || extent_cell(prefab, ax + 1, ay + 1);
}

/* the wod-bridges unit: whether sample (@sx, @sy) lies within half a
 * tile of a cell of a bridge's measured span (its footprint left out) */
static gboolean
span_covers(
	const LfWodPlacement *p,
	const Prefab         *prefab,
	gfloat                sx,
	gfloat                sy
){
	gfloat c;
	gfloat s;
	gfloat wx;
	gfloat wy;
	gfloat lx;
	gfloat ly;
	gint ax;
	gint ay;

	if (prefab->ext_mask == NULL || p->scale <= 0.0f)
		return FALSE;
	c = cosf(p->rotation * (gfloat)G_PI / 180.0f);
	s = sinf(p->rotation * (gfloat)G_PI / 180.0f);
	wx = (sx - (gfloat)p->terrain_x) / p->scale;
	wy = (sy - (gfloat)p->terrain_y) / p->scale;
	lx = wx * c - wy * s;
	ly = wx * s + wy * c;
	ax = (gint)floorf(lx - 0.5f);
	ay = (gint)floorf(ly - 0.5f);
	return extent_cell(prefab, ax, ay) || extent_cell(prefab, ax + 1, ay) ||
	       extent_cell(prefab, ax, ay + 1) || extent_cell(prefab, ax + 1, ay + 1);
}

/* the wod-bridges unit: whether sample (@sx, @sy) lies only along parts
 * of a bridge in @skip (left out), none kept */
static gboolean
span_skipped(
	LfWodLocations       *self,
	const LfWodPlacement *p,
	const Prefab         *prefab,
	guint32               skip,
	gfloat                sx,
	gfloat                sy
){
	gdouble a0[32];
	gdouble a1[32];
	guint index[32];
	gdouble along;
	gboolean in_skipped;
	guint n;
	guint k;

	if (skip == 0 || p->scale <= 0.0f)
		return FALSE;
	n = span_parts(self, prefab, a0, a1, index, G_N_ELEMENTS(a0));
	along = ((gdouble)(sx - (gfloat)p->terrain_x) * sin((gdouble)p->rotation * G_PI / 180.0) +
	         (gdouble)(sy - (gfloat)p->terrain_y) * cos((gdouble)p->rotation * G_PI / 180.0)) / (gdouble)p->scale;
	in_skipped = FALSE;
	for (k = 0; k < n; k++) {
		if (along < a0[k] - 0.5 || along > a1[k] + 0.5)
			continue;
		if ((skip & (1u << index[k])) == 0)
			return FALSE;
		in_skipped = TRUE;
	}
	return in_skipped;
}

gboolean
lf_wod_locations_dock_covers(
	LfWodLocations       *self,
	const LfWodPlacement *placement,
	gint                  x,
	gint                  y
){
	const Prefab *prefab;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), FALSE);
	g_return_val_if_fail(placement != NULL, FALSE);

	prefab = find_prefab(self, placement->prefab);
	return prefab != NULL && dock_covers(placement, prefab, (gfloat)x, (gfloat)y);
}

/* the box (the dock's own pixel's samples) around everything
 * dock_covers() can answer TRUE for */
static void
dock_bounds(
	const LfWodPlacement *p,
	const Prefab         *prefab,
	gfloat               *x0,
	gfloat               *x1,
	gfloat               *y0,
	gfloat               *y1
){
	gfloat c;
	gfloat s;
	guint k;

	footprint(p, prefab, x0, x1, y0, y1);
	if (prefab->ext_mask == NULL)
		return;
	c = cosf(p->rotation * (gfloat)G_PI / 180.0f);
	s = sinf(p->rotation * (gfloat)G_PI / 180.0f);
	for (k = 0; k < 4; k++) {
		gfloat lx;
		gfloat ly;
		gfloat wx;
		gfloat wy;

		/* the extent's corners, half a tile out */
		lx = (gfloat)(prefab->ext_x0 + ((k & 1) ? prefab->ext_w : 0)) + ((k & 1) ? 0.5f : -0.5f);
		ly = (gfloat)(prefab->ext_y0 + ((k & 2) ? prefab->ext_h : 0)) + ((k & 2) ? 0.5f : -0.5f);
		wx = (lx * c + ly * s) * p->scale + (gfloat)p->terrain_x;
		wy = (-lx * s + ly * c) * p->scale + (gfloat)p->terrain_y;
		*x0 = MIN(*x0, wx);
		*x1 = MAX(*x1, wx);
		*y0 = MIN(*y0, wy);
		*y1 = MAX(*y1, wy);
	}
}

/* a dock's window: what it covers and @band samples around (whole samples) */
typedef struct {
	gint    x0;
	gint    y0;
	gint    w;
	gint    h;
	gint    band;
	guint8 *dist;   /* w x h: samples from the covered ones (0 inside), capped */
} Window;

static void
window_clear(Window *win)
{
	g_clear_pointer(&win->dist, g_free);
}

/* the window's box at (@p's place) without the distances */
static void
window_box(
	const LfWodPlacement *p,
	const Prefab         *prefab,
	gint                  band,
	Window               *win
){
	gfloat x0;
	gfloat x1;
	gfloat y0;
	gfloat y1;

	dock_bounds(p, prefab, &x0, &x1, &y0, &y1);
	win->band = band;
	win->x0 = (gint)floorf(x0) - band - 1;
	win->y0 = (gint)floorf(y0) - band - 1;
	win->w = (gint)ceilf(x1) + band + 1 - win->x0 + 1;
	win->h = (gint)ceilf(y1) + band + 1 - win->y0 + 1;
	win->dist = NULL;
}

/*
 * window_build:
 * The window and the chessboard distance of each of its samples from
 * the samples the dock covers (two passes; capped at 255), in the dock's
 * own pixel's sample coordinates.
 */
static void
window_build(
	const LfWodPlacement *p,
	const Prefab         *prefab,
	gint                  band,
	Window               *win
){
	guint8 *d;
	gint x;
	gint y;

	window_box(p, prefab, band, win);
	d = g_malloc((gsize)win->w * (gsize)win->h);
	win->dist = d;
	for (y = 0; y < win->h; y++)
		for (x = 0; x < win->w; x++)
			d[y * win->w + x] = dock_covers(p, prefab, (gfloat)(win->x0 + x), (gfloat)(win->y0 + y)) ? 0 : 255;
	/* forward: from the west, south-west, south and south-east */
	for (y = 0; y < win->h; y++) {
		for (x = 0; x < win->w; x++) {
			guint best;

			best = d[y * win->w + x];
			if (x > 0)
				best = MIN(best, (guint)d[y * win->w + x - 1] + 1);
			if (y > 0) {
				best = MIN(best, (guint)d[(y - 1) * win->w + x] + 1);
				if (x > 0)
					best = MIN(best, (guint)d[(y - 1) * win->w + x - 1] + 1);
				if (x + 1 < win->w)
					best = MIN(best, (guint)d[(y - 1) * win->w + x + 1] + 1);
			}
			d[y * win->w + x] = (guint8)MIN(best, 255u);
		}
	}
	/* backward: from the east, north-east, north and north-west */
	for (y = win->h - 1; y >= 0; y--) {
		for (x = win->w - 1; x >= 0; x--) {
			guint best;

			best = d[y * win->w + x];
			if (x + 1 < win->w)
				best = MIN(best, (guint)d[y * win->w + x + 1] + 1);
			if (y + 1 < win->h) {
				best = MIN(best, (guint)d[(y + 1) * win->w + x] + 1);
				if (x + 1 < win->w)
					best = MIN(best, (guint)d[(y + 1) * win->w + x + 1] + 1);
				if (x > 0)
					best = MIN(best, (guint)d[(y + 1) * win->w + x - 1] + 1);
			}
			d[y * win->w + x] = (guint8)MIN(best, 255u);
		}
	}
}

/* whether @p's window with @band samples fits its pixel off the edges */
static gboolean
band_fits(
	const LfWodPlacement *p,
	const Prefab         *prefab,
	gint                  band
){
	Window win;

	window_box(p, prefab, band, &win);
	return win.x0 >= 1 && win.y0 >= 1 && win.x0 + win.w - 1 <= HDIM - 2 && win.y0 + win.h - 1 <= HDIM - 2;
}

/* the highest and lowest ground the dock covers in its own pixel off the
 * town, the lowest river water there (NaN without), and the lowest
 * ground of the town's own samples it covers (@town: whether any) */
static gboolean
covered_range(
	const LfWodPlacement *p,
	const Prefab         *prefab,
	const gfloat         *heights,
	const gfloat         *river,
	const LfTerrainRect  *rect,
	gfloat               *low,
	gfloat               *high,
	gfloat               *water,
	gfloat               *town_low,
	gboolean             *town
){
	gfloat x0;
	gfloat x1;
	gfloat y0;
	gfloat y1;
	gboolean any;
	gint x;
	gint y;

	*low = G_MAXFLOAT;
	*high = -G_MAXFLOAT;
	*water = NAN;
	*town_low = G_MAXFLOAT;
	*town = FALSE;
	any = FALSE;
	dock_bounds(p, prefab, &x0, &x1, &y0, &y1);
	for (y = MAX((gint)floorf(y0), 0); y <= MIN((gint)ceilf(y1), HDIM - 1); y++) {
		for (x = MAX((gint)floorf(x0), 0); x <= MIN((gint)ceilf(x1), HDIM - 1); x++) {
			gfloat h;

			if (!dock_covers(p, prefab, (gfloat)x, (gfloat)y))
				continue;
			h = heights[y * HDIM + x];
			if (in_rect(rect, x, y)) {
				*town_low = MIN(*town_low, h);
				*town = TRUE;
				continue;
			}
			*low = MIN(*low, h);
			*high = MAX(*high, h);
			if (river != NULL && isfinite(river[y * HDIM + x]))
				*water = isnan(*water) ? river[y * HDIM + x] : MIN(*water, river[y * HDIM + x]);
			any = TRUE;
		}
	}
	return any;
}

/* whether the dock at @p covers any sample of the classic town */
static gboolean
touches_town(
	const LfWodPlacement *p,
	const Prefab         *prefab,
	const LfTerrainRect  *rect
){
	gfloat x0;
	gfloat x1;
	gfloat y0;
	gfloat y1;
	gint x;
	gint y;

	if (rect == NULL || rect->x_max <= rect->x_min)
		return FALSE;
	dock_bounds(p, prefab, &x0, &x1, &y0, &y1);
	if (x1 < rect->x_min || x0 > rect->x_max || y1 < rect->y_min || y0 > rect->y_max)
		return FALSE;
	for (y = (gint)floorf(y0); y <= (gint)ceilf(y1); y++)
		for (x = (gint)floorf(x0); x <= (gint)ceilf(x1); x++)
			if (in_rect(rect, x, y) && dock_covers(p, prefab, (gfloat)x, (gfloat)y))
				return TRUE;
	return FALSE;
}

/*
 * find_coast:
 * The nearest spot (whole tiles within LF_WOD_LOCATIONS_COAST_REACH,
 * the shortest straight distance, ties to the first scanned south to
 * north, west to east) where the ground under the dock's centre is
 * within LF_WOD_LOCATIONS_COAST_RISE of the sea and the harbour (the
 * dock's whole extent and its band) fits the pixel, nothing of it on the
 * classic town.  @ground is the pixel's heights before the docks are dug.
 */
static gboolean
find_coast(
	const LfWodPlacement *p,
	const Prefab         *prefab,
	const gfloat         *ground,
	gfloat                ocean,
	const LfTerrainRect  *classic_rect,
	LfWodPlacement       *out
){
	const gfloat coast = LF_WOD_LOCATIONS_COAST_RISE / (LF_TERRAIN_MAX_HEIGHT * LF_TERRAIN_DEFAULT_SCALE);
	gint best;
	gint dx;
	gint dy;

	best = G_MAXINT;
	for (dy = -LF_WOD_LOCATIONS_COAST_REACH; dy <= LF_WOD_LOCATIONS_COAST_REACH; dy++) {
		for (dx = -LF_WOD_LOCATIONS_COAST_REACH; dx <= LF_WOD_LOCATIONS_COAST_REACH; dx++) {
			LfWodPlacement moved;
			gint x;
			gint y;

			if (dx * dx + dy * dy >= best || (dx == 0 && dy == 0))
				continue;
			x = p->terrain_x + dx;
			y = p->terrain_y + dy;
			if (x < 0 || y < 0 || x >= HDIM || y >= HDIM)
				continue;
			if (ground[y * HDIM + x] - ocean > coast || in_rect(classic_rect, x, y))
				continue;
			moved = *p;
			moved.terrain_x = x;
			moved.terrain_y = y;
			if (!band_fits(&moved, prefab, harbour_band(ground[y * HDIM + x] - ocean)) ||
			    touches_town(&moved, prefab, classic_rect))
				continue;
			*out = moved;
			best = dx * dx + dy * dy;
		}
	}
	return best != G_MAXINT;
}

/* the lowest of @low and the ground of the dock's window with @band
 * samples around it, in its own pixel off the town */
static gfloat
window_low(
	const LfWodPlacement *at,
	const Prefab         *prefab,
	gint                  band,
	const gfloat         *heights,
	const LfTerrainRect  *rect,
	gfloat                low
){
	Window win;
	gint wx;
	gint wy;

	window_build(at, prefab, band, &win);
	for (wy = 0; wy < win.h; wy++) {
		for (wx = 0; wx < win.w; wx++) {
			gint x;
			gint y;

			x = win.x0 + wx;
			y = win.y0 + wy;
			if (x < 0 || y < 0 || x > HDIM - 1 || y > HDIM - 1 || in_rect(rect, x, y) ||
			    win.dist[wy * win.w + wx] >= win.band)
				continue;
			low = MIN(low, heights[y * HDIM + x]);
		}
	}
	window_clear(&win);
	return low;
}

/*
 * plan_dock:
 * What the wod-docks unit does with one dock, decided from its own
 * pixel's ground before any dock is dug (so every pixel its basin
 * reaches decides the same).  A dock the lists lay out inside the town
 * first moves out the way it faces to the town's edge; then:
 *
 * - a harbour where the pixel holds sea and the ground at the dock's
 *   centre is at most LF_WOD_LOCATIONS_HARBOUR_RISE over it: everything
 *   the dock covers is dug just under the sea's level, the band sloping
 *   back over about one in two (the sea fills it);
 * - moved to the coast first where the pixel holds sea but the ground is
 *   too high (the moved harbour fits its pixel and keeps off the town, so
 *   only its own pixel digs it);
 * - at the town's edge (the lists lay most docks out so: the landing on
 *   the town's ground, which is never dug), the water at the town's
 *   ground under the landing: a harbour when that is the sea's level, a
 *   pond of its own otherwise;
 * - a pond everywhere else: a basin under everything the dock covers,
 *   its water at the lowest ground of its window (or the river water
 *   there, when lower) and the floor just under it.  The deck stands at
 *   the water in every case.
 */
static void
plan_dock(
	LfWodLocations       *self,
	guint                 global,
	const LfWodPlacement *p,
	const Prefab         *prefab,
	const gfloat         *heights,
	const gfloat         *classic,
	const gfloat         *river,
	const LfTerrainRect  *classic_rect,
	gboolean              sea,
	LfWodDockPlan        *plan
){
	const gfloat ocean = LF_TERRAIN_OCEAN_ELEVATION / LF_TERRAIN_MAX_HEIGHT;
	const gfloat rise = LF_WOD_LOCATIONS_HARBOUR_RISE / (LF_TERRAIN_MAX_HEIGHT * LF_TERRAIN_DEFAULT_SCALE);
	LfWodPlacement at;
	LfWodPlacement moved;
	gboolean harbour;
	gfloat centre;
	gfloat low;
	gfloat high;
	gfloat water;
	gfloat town_low;
	gboolean town;
	gboolean coast;

	(void)self;
	memset(plan, 0, sizeof(*plan));
	plan->placement = global;
	plan->kind = LF_WOD_DOCK_NONE;
	at = *p;
	/* laid out inside the town (the lists put every dock 9 or 10 tiles
	 * from the pixel's middle, facing away from it, whatever the town's
	 * size): out the way it faces until its anchor is the town's last
	 * sample that way, so the landing meets the town's edge and the pier
	 * and the boats are beyond it */
	if (in_rect(classic_rect, at.terrain_x, at.terrain_y)) {
		gint fx;
		gint fy;
		gint steps;

		fx = (gint)lroundf(sinf(at.rotation * (gfloat)G_PI / 180.0f));
		fy = (gint)lroundf(cosf(at.rotation * (gfloat)G_PI / 180.0f));
		for (steps = 0; (fx != 0 || fy != 0) && steps < HDIM &&
		     in_rect(classic_rect, at.terrain_x + fx, at.terrain_y + fy); steps++) {
			at.terrain_x += fx;
			at.terrain_y += fy;
			plan->moved = TRUE;
		}
	}
	centre = heights[CLAMP(at.terrain_y, 0, HDIM - 1) * HDIM + CLAMP(at.terrain_x, 0, HDIM - 1)];
	harbour = sea && centre - ocean <= rise;
	coast = FALSE;
	if (sea && !harbour && find_coast(&at, prefab, classic != NULL ? classic : heights, ocean, classic_rect,
	                                  &moved)) {
		at = moved;
		plan->moved = TRUE;
		coast = TRUE;
		harbour = TRUE;
	}
	plan->x = at.terrain_x;
	plan->y = at.terrain_y;
	if (!covered_range(&at, prefab, heights, river, classic_rect, &low, &high, &water, &town_low, &town)) {
		/* all of it over the town (or off the pixel): the ground at its centre */
		low = high = town ? town_low : centre;
	}
	/* a dock laid out at the town's edge (its landing on the town's
	 * ground, which is never dug): the deck and its water at that ground,
	 * the sea's level when the town stands at the sea; a pond there may
	 * stand over the ground falling away from the town, which a bank
	 * holds in (dig()), its band as wide as either drop needs */
	if (town && !coast) {
		if (sea && town_low - ocean <= HARBOUR_DEPTH) {
			plan->kind = LF_WOD_DOCK_HARBOUR;
			plan->level = ocean;
			plan->floor = ocean - HARBOUR_DEPTH;
			plan->band = harbour_band(high - plan->floor);
			return;
		}
		plan->kind = LF_WOD_DOCK_POND;
		plan->level = town_low;
		plan->floor = plan->level - HARBOUR_DEPTH;
		low = window_low(&at, prefab, harbour_band(high - plan->floor), heights, classic_rect, low);
		plan->band = harbour_band(MAX(high - plan->floor, plan->level - low));
		return;
	}
	if (harbour) {
		plan->kind = LF_WOD_DOCK_HARBOUR;
		plan->level = ocean;
		plan->floor = ocean - HARBOUR_DEPTH;
		plan->band = harbour_band(high - ocean);
		return;
	}
	/* the pond: its water no higher than the lowest ground of its window
	 * (the band a first guess sizes), so it never spills over the bank */
	low = window_low(&at, prefab, harbour_band(high - low), heights, classic_rect, low);
	plan->kind = LF_WOD_DOCK_POND;
	plan->level = isfinite(water) ? MIN(low, water) : low;
	plan->floor = plan->level - HARBOUR_DEPTH;
	plan->band = harbour_band(high - plan->floor);
}

/* whether the pixel's ground (its classic heights) reaches the sea */
static gboolean
pixel_has_sea(
	const gfloat *heights,
	const gfloat *classic
){
	const gfloat ocean = LF_TERRAIN_OCEAN_ELEVATION / LF_TERRAIN_MAX_HEIGHT;
	gint k;

	for (k = 0; k < HDIM * HDIM; k++)
		if ((classic != NULL ? classic[k] : heights[k]) <= ocean + 1e-6f)
			return TRUE;
	return FALSE;
}

guint
lf_wod_locations_plan_docks(
	LfWodLocations      *self,
	gint                 map_x,
	gint                 map_y,
	const gfloat        *heights,
	const gfloat        *classic,
	const gfloat        *river,
	const LfTerrainRect *classic_rect,
	GArray              *out
){
	gboolean sea;
	guint start;
	guint n;
	guint planned;
	guint i;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0);
	g_return_val_if_fail(heights != NULL, 0);
	g_return_val_if_fail(out != NULL, 0);

	if (!self->sorted || map_x < 0 || map_x >= MAP_WIDTH || map_y < 0 || map_y >= MAP_HEIGHT)
		return 0;
	start = pixel_range(self, pixel_key(map_x, map_y), &n);
	sea = FALSE;
	planned = 0;
	for (i = start; i < start + n; i++) {
		const LfWodPlacement *p;
		const Prefab *prefab;
		LfWodDockPlan plan;

		p = &g_array_index(self->placements, LfWodPlacement, i);
		if (p->kind != LF_WOD_PLACEMENT_PORT)
			continue;
		prefab = find_prefab(self, p->prefab);
		if (prefab == NULL)
			continue;
		/* the pixel holds sea (its classic ground at the sea's level) */
		if (planned == 0)
			sea = pixel_has_sea(heights, classic);
		plan_dock(self, i, p, prefab, heights, classic, river, classic_rect, sea, &plan);
		g_array_append_val(out, plan);
		planned++;
	}
	return planned;
}

/* the neighbour sharing sample (@x, @y) of a pixel's edge lies in its
 * own town's rectangle (asked through @nb; FALSE without) */
static gboolean
edge_in_town(
	const LfWodDockNeighbours *nb,
	gint                       map_x,
	gint                       map_y,
	gint                       x,
	gint                       y
){
	gint dx;
	gint dy;

	if (nb == NULL || nb->rect == NULL)
		return FALSE;
	for (dy = -1; dy <= 1; dy++) {
		for (dx = -1; dx <= 1; dx++) {
			LfTerrainRect rect;
			gint nx;
			gint ny;

			/* (@x, @y) in the neighbour (east is +x, north is -map_y) */
			if ((dx == 0 && dy == 0) || (dx < 0 && x != 0) || (dx > 0 && x != HDIM - 1) ||
			    (dy < 0 && y != 0) || (dy > 0 && y != HDIM - 1))
				continue;
			nx = x - dx * TDIM;
			ny = y - dy * TDIM;
			if (nb->rect(nb->user_data, map_x + dx, map_y - dy, &rect) && in_rect(&rect, nx, ny))
				return TRUE;
		}
	}
	return FALSE;
}

/*
 * dig:
 * One dock's basin in pixel (@map_x, @map_y), the dock in its own pixel
 * @ox, @oy samples off (its own pixel's sample (x, y) is this pixel's
 * (x + @ox, y + @oy)).  Covered samples go to the plan's floor, the band
 * slopes back with a smoothstep, only ever lowering; where a pond's band
 * ground lies under its water, the two samples next to the basin are
 * raised just over it and the band slopes from there back down to the
 * ground (a bank: the water never spills).  A pond's water
 * (@river, allocated when NULL) lies over the dug ground up to its
 * shore; its wet samples are marked in @pond (allocated when NULL), for
 * the water tiles.  A harbour clears river water over its window (the
 * sea fills it).  The town's samples stay as they are, here and on an
 * edge shared with a neighbour's town, so both sides of an edge agree.
 * Returns whether any sample was dug.
 */
static gboolean
dig(
	const LfWodDockPlan       *plan,
	const LfWodPlacement      *p,
	const Prefab              *prefab,
	gint                       map_x,
	gint                       map_y,
	gint                       ox,
	gint                       oy,
	gfloat                    *heights,
	gfloat                    *classic,
	gfloat                   **river,
	guint8                   **pond,
	const LfTerrainRect       *classic_rect,
	const LfWodDockNeighbours *nb
){
	LfWodPlacement at;
	Window win;
	gboolean any;
	gint wx;
	gint wy;

	at = *p;
	at.terrain_x = plan->x;
	at.terrain_y = plan->y;
	window_box(&at, prefab, plan->band, &win);
	/* nothing of it here */
	if (win.x0 + ox > HDIM - 1 || win.y0 + oy > HDIM - 1 || win.x0 + win.w - 1 + ox < 0 ||
	    win.y0 + win.h - 1 + oy < 0)
		return FALSE;
	window_build(&at, prefab, plan->band, &win);
	any = FALSE;
	for (wy = 0; wy < win.h; wy++) {
		for (wx = 0; wx < win.w; wx++) {
			gfloat d;
			gfloat w;
			gfloat *h;
			gfloat pre;
			guint ring;
			gboolean levee;
			gint x;
			gint y;
			gsize at_k;

			x = win.x0 + wx + ox;
			y = win.y0 + wy + oy;
			if (x < 0 || y < 0 || x > HDIM - 1 || y > HDIM - 1)
				continue;
			d = (gfloat)win.dist[wy * win.w + wx] / (gfloat)plan->band;
			if (d >= 1.0f)
				continue;
			if (in_rect(classic_rect, x, y))
				continue;
			if ((x == 0 || y == 0 || x == HDIM - 1 || y == HDIM - 1) && edge_in_town(nb, map_x, map_y, x, y))
				continue;
			at_k = (gsize)y * HDIM + (gsize)x;
			w = 1.0f - d * d * (3.0f - 2.0f * d);
			h = &heights[at_k];
			pre = *h;
			ring = win.dist[wy * win.w + wx];
			levee = FALSE;
			/* a pond dug earlier (or a river) already has this sample
			 * under higher water.  A later pond's band must not lower
			 * the ground part way and rewrite that water down onto it:
			 * the two basins overlap, and the higher water keeps the
			 * sample.  A harbour still digs (the sea replaces a pond). */
			if (plan->kind == LF_WOD_DOCK_POND && *river != NULL && isfinite((*river)[at_k]) &&
			    (*river)[at_k] > plan->level && pre <= (*river)[at_k])
				continue;
			if (plan->kind == LF_WOD_DOCK_POND && ring > 0 && pre < plan->level) {
				gfloat bank;
				gfloat t;

				/* ground lower than the pond around it: a bank just over
				 * the water next to the basin (the water stays in), its
				 * outer side sloping back down over the band; never over
				 * water already there (a dock dug before this one, a
				 * river) */
				if (*river != NULL && isfinite((*river)[at_k]))
					continue;
				bank = plan->level + POND_LEVEE;
				t = ring <= POND_LEVEE_RING ? 0.0f :
				    (gfloat)(ring - POND_LEVEE_RING) / (gfloat)MAX(plan->band - POND_LEVEE_RING, 1);
				t = MIN(t, 1.0f);
				bank = pre + (bank - pre) * (1.0f - t * t * (3.0f - 2.0f * t));
				if (*h < bank)
					*h = bank;
				if (classic != NULL && classic[at_k] < bank)
					classic[at_k] = bank;
				levee = ring <= POND_LEVEE_RING;
			} else {
				if (*h > plan->floor)
					*h += (plan->floor - *h) * w;
				if (classic != NULL && classic[at_k] > plan->floor)
					classic[at_k] += (plan->floor - classic[at_k]) * w;
			}
			any = TRUE;

			if (plan->kind == LF_WOD_DOCK_HARBOUR) {
				if (*river != NULL)
					(*river)[at_k] = NAN;
				continue;
			}
			/* the pond's water up to its shore: under the dock, on the
			 * banks dug down to it and against the raised ones */
			if (*h <= plan->level + POND_SHORE && (ring == 0 || pre >= plan->level || levee)) {
				if (*river == NULL) {
					gsize k;

					*river = g_new(gfloat, (gsize)HDIM * HDIM);
					for (k = 0; k < (gsize)HDIM * HDIM; k++)
						(*river)[k] = NAN;
				}
				(*river)[at_k] = plan->level;
				if (*h < plan->level && pond != NULL) {
					if (*pond == NULL)
						*pond = g_malloc0((gsize)HDIM * HDIM);
					(*pond)[at_k] = 1;
				}
			} else if (*river != NULL) {
				(*river)[at_k] = NAN;
			}
		}
	}
	window_clear(&win);
	return any;
}

/* @win grown a pixel's width the way @p faces (where it may move out of
 * its town to) */
static void
facing_reach(
	const LfWodPlacement *p,
	Window               *win
){
	gint fx;
	gint fy;

	fx = (gint)lroundf(sinf(p->rotation * (gfloat)G_PI / 180.0f));
	fy = (gint)lroundf(cosf(p->rotation * (gfloat)G_PI / 180.0f));
	if (fx < 0)
		win->x0 -= TDIM;
	if (fx != 0)
		win->w += TDIM;
	if (fy < 0)
		win->y0 -= TDIM;
	if (fy != 0)
		win->h += TDIM;
}

/* a plan with the dock it digs, for the order every pixel digs in */
typedef struct {
	LfWodDockPlan plan;
	gint          ox;
	gint          oy;
} Dig;

static gint
dig_compare(
	gconstpointer a,
	gconstpointer b
){
	const Dig *da;
	const Dig *db;

	da = (const Dig *)a;
	db = (const Dig *)b;
	return da->plan.placement < db->plan.placement ? -1 : da->plan.placement > db->plan.placement ? 1 : 0;
}

guint
lf_wod_locations_shape_docks(
	LfWodLocations            *self,
	gint                       map_x,
	gint                       map_y,
	gfloat                    *heights,
	gfloat                    *classic,
	gfloat                   **river,
	guint8                   **pond,
	const LfTerrainRect       *classic_rect,
	LfTerrainSample           *sample,
	const LfWodDockNeighbours *neighbours
){
	g_autoptr(GArray) own = NULL;
	g_autoptr(GArray) digs = NULL;
	guint start;
	guint n;
	guint shaped;
	guint i;
	gint dx;
	gint dy;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0);
	g_return_val_if_fail(heights != NULL, 0);
	g_return_val_if_fail(river != NULL, 0);

	if (!self->sorted || map_x < 0 || map_x >= MAP_WIDTH || map_y < 0 || map_y >= MAP_HEIGHT)
		return 0;

	/* this pixel's docks, planned from its ground before any is dug */
	own = g_array_new(FALSE, FALSE, sizeof(LfWodDockPlan));
	(void)lf_wod_locations_plan_docks(self, map_x, map_y, heights, classic, *river, classic_rect, own);
	start = pixel_range(self, pixel_key(map_x, map_y), &n);
	digs = g_array_new(FALSE, FALSE, sizeof(Dig));
	for (i = 0; i < own->len; i++) {
		const LfWodDockPlan *plan;
		Dig d;

		plan = &g_array_index(own, LfWodDockPlan, i);
		/* recorded for the scene build, the nature and the deck's height */
		if (sample != NULL)
			lf_terrain_sample_add_dock(sample, plan->placement - start, plan->x, plan->y, plan->moved,
			                           plan->level);
		d.plan = *plan;
		d.ox = 0;
		d.oy = 0;
		g_array_append_val(digs, d);
	}

	/* the neighbours' docks whose basins can reach this pixel (each
	 * planned from its own pixel's ground, through @neighbours) */
	for (dy = -1; neighbours != NULL && neighbours->plan != NULL && dy <= 1; dy++) {
		for (dx = -1; dx <= 1; dx++) {
			guint nstart;
			guint nn;
			gint nx;
			gint ny;

			nx = map_x + dx;
			ny = map_y + dy;
			if ((dx == 0 && dy == 0) || nx < 0 || nx >= MAP_WIDTH || ny < 0 || ny >= MAP_HEIGHT)
				continue;
			nstart = pixel_range(self, pixel_key(nx, ny), &nn);
			for (i = nstart; i < nstart + nn; i++) {
				const LfWodPlacement *p;
				const Prefab *prefab;
				Window win;
				Dig d;

				p = &g_array_index(self->placements, LfWodPlacement, i);
				if (p->kind != LF_WOD_PLACEMENT_PORT)
					continue;
				prefab = find_prefab(self, p->prefab);
				if (prefab == NULL)
					continue;
				/* its widest basin where the lists put it, and anywhere
				 * out the way it faces (a dock inside its town moves out
				 * to the town's edge; one moved to the coast keeps its
				 * basin in its own pixel) */
				d.ox = dx * TDIM;
				d.oy = -dy * TDIM;
				window_box(p, prefab, LF_WOD_LOCATIONS_HARBOUR_BAND, &win);
				facing_reach(p, &win);
				if (win.x0 + d.ox > HDIM - 1 || win.y0 + d.oy > HDIM - 1 ||
				    win.x0 + win.w - 1 + d.ox < 0 || win.y0 + win.h - 1 + d.oy < 0)
					continue;
				if (!neighbours->plan(neighbours->user_data, i, &d.plan) ||
				    d.plan.kind == LF_WOD_DOCK_NONE)
					continue;
				g_array_append_val(digs, d);
			}
		}
	}

	/* dug in the index's order, the same in every pixel */
	g_array_sort(digs, dig_compare);
	shaped = 0;
	for (i = 0; i < digs->len; i++) {
		const Dig *d;
		const LfWodPlacement *p;

		d = &g_array_index(digs, Dig, i);
		p = &g_array_index(self->placements, LfWodPlacement, d->plan.placement);
		if (dig(&d->plan, p, find_prefab(self, p->prefab), map_x, map_y, d->ox, d->oy, heights, classic, river,
		        pond, classic_rect, neighbours) && d->ox == 0 && d->oy == 0)
			shaped++;
	}
	return shaped;
}

guint
lf_wod_locations_flatten_ground(
	LfWodLocations      *self,
	gint                 map_x,
	gint                 map_y,
	gfloat              *heights,
	gfloat              *classic,
	gfloat              *river,
	const LfTerrainRect *classic_rect,
	LfRoadNetwork       *roads
){
	g_autofree guint8 *ribbon = NULL;
	guint start;
	guint n;
	guint flattened;
	guint i;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0);
	g_return_val_if_fail(heights != NULL, 0);

	/* the workers never sort: lf_wod_locations_get_for_vfs() did */
	if (!self->sorted || map_x < 0 || map_x >= MAP_WIDTH || map_y < 0 || map_y >= MAP_HEIGHT)
		return 0;
	start = pixel_range(self, pixel_key(map_x, map_y), &n);
	if (n > 0)
		ribbon = lf_wod_locations_road_ribbon(roads, map_x, map_y);
	flattened = 0;
	for (i = start; i < start + n; i++) {
		const LfWodPlacement *p;
		const Prefab *prefab;
		LfWodPlacement fitted;
		gfloat x0;
		gfloat x1;
		gfloat y0;
		gfloat y1;
		gint ix0;
		gint ix1;
		gint iy0;
		gint iy1;
		gdouble sum;
		guint count;
		gfloat target;
		gint x;
		gint y;

		p = &g_array_index(self->placements, LfWodPlacement, i);
		if (p->kind != LF_WOD_PLACEMENT_GROUND)
			continue;
		prefab = find_prefab(self, p->prefab);
		if (prefab == NULL || !stands(p, prefab, classic_rect))
			continue;
		/* flattened where it stands off librefall's roads (pack gaps) */
		if (lf_wod_locations_fit_roads(self, p, ribbon, classic_rect, &fitted) == LF_WOD_ROAD_DROPPED)
			continue;
		p = &fitted;
		footprint(p, prefab, &x0, &x1, &y0, &y1);

		/* the band must stay off the pixel's edge samples */
		ix0 = (gint)floorf(x0) - LF_WOD_LOCATIONS_FLATTEN_BAND;
		ix1 = (gint)ceilf(x1) + LF_WOD_LOCATIONS_FLATTEN_BAND;
		iy0 = (gint)floorf(y0) - LF_WOD_LOCATIONS_FLATTEN_BAND;
		iy1 = (gint)ceilf(y1) + LF_WOD_LOCATIONS_FLATTEN_BAND;
		if (ix0 < 1 || iy0 < 1 || ix1 > HDIM - 2 || iy1 > HDIM - 2)
			continue;

		/* the target: the average inside the footprint (its centre
		 * sample when the footprint holds none) */
		sum = 0.0;
		count = 0;
		for (y = (gint)ceilf(y0); (gfloat)y <= y1; y++) {
			for (x = (gint)ceilf(x0); (gfloat)x <= x1; x++) {
				sum += heights[y * HDIM + x];
				count++;
			}
		}
		target = count > 0 ? (gfloat)(sum / (gdouble)count) :
		         heights[p->terrain_y * HDIM + p->terrain_x];

		/* flat inside, a smoothstep back to the terrain over the band */
		for (y = iy0; y <= iy1; y++) {
			for (x = ix0; x <= ix1; x++) {
				gfloat dx;
				gfloat dy;
				gfloat d;
				gfloat w;

				dx = MAX(0.0f, MAX(x0 - (gfloat)x, (gfloat)x - x1));
				dy = MAX(0.0f, MAX(y0 - (gfloat)y, (gfloat)y - y1));
				d = MAX(dx, dy) / (gfloat)LF_WOD_LOCATIONS_FLATTEN_BAND;
				if (d >= 1.0f)
					continue;
				w = 1.0f - d * d * (3.0f - 2.0f * d);
				heights[y * HDIM + x] += (target - heights[y * HDIM + x]) * w;
				if (classic != NULL)
					classic[y * HDIM + x] += (target - classic[y * HDIM + x]) * w;
				/* the flattened ground holds no river water, as a town's */
				if (river != NULL)
					river[y * HDIM + x] = NAN;
			}
		}
		flattened++;
	}
	return flattened;
}

guint
lf_wod_locations_shape_terrain(
	LfWodLocations            *self,
	gint                       map_x,
	gint                       map_y,
	gfloat                    *heights,
	gfloat                    *classic,
	gfloat                   **river,
	guint8                   **pond,
	const LfTerrainRect       *classic_rect,
	LfRoadNetwork             *roads,
	LfTerrainSample           *sample,
	const LfWodDockNeighbours *neighbours
){
	guint shaped;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0);
	g_return_val_if_fail(heights != NULL, 0);
	g_return_val_if_fail(river != NULL, 0);

	shaped = lf_wod_locations_flatten_ground(self, map_x, map_y, heights, classic, *river, classic_rect, roads);
	shaped += lf_wod_locations_shape_docks(self, map_x, map_y, heights, classic, river, pond, classic_rect,
	                                       sample, neighbours);
	return shaped;
}

gboolean
lf_wod_locations_clearance(
	LfWodLocations  *self,
	LfTerrainSample *sample,
	guint8          *mask
){
	g_autofree guint8 *ribbon = NULL;
	LfTerrainRect rect_store;
	const LfTerrainRect *rect;
	const LfWodPlacement *list;
	gboolean any;
	gint map_x;
	gint map_y;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), FALSE);
	g_return_val_if_fail(sample != NULL, FALSE);
	g_return_val_if_fail(mask != NULL, FALSE);

	lf_terrain_sample_get_map_pixel(sample, &map_x, &map_y);
	list = lf_wod_locations_get_placements(self, map_x, map_y, &n);
	rect = sample_rect(sample, &rect_store);
	if (n > 0)
		ribbon = lf_wod_locations_road_ribbon(lf_terrain_sample_get_roads(sample), map_x, map_y);
	any = FALSE;
	for (i = 0; i < n; i++) {
		const Prefab *prefab;
		LfWodPlacement fitted;
		guint32 skip;
		gfloat x0;
		gfloat x1;
		gfloat y0;
		gfloat y1;
		gint x;
		gint y;

		if (list[i].kind == LF_WOD_PLACEMENT_OVERLAPPING)
			continue;
		prefab = find_prefab(self, list[i].prefab);
		if (prefab == NULL || !stands(&list[i], prefab, rect))
			continue;
		if (lf_wod_locations_fit_roads(self, &list[i], ribbon, rect, &fitted) == LF_WOD_ROAD_DROPPED)
			continue;
		/* a dock moved to the coast keeps its harbour clear there; nothing
		 * grows under any part of a dock (its measured extent) */
		(void)lf_terrain_sample_get_dock_move(sample, i, &fitted.terrain_x, &fitted.terrain_y);
		/* the wod-bridges unit: a measured bridge keeps clear the cells its
		 * span covers (its footprint's box, turned 45 degrees, would clear a
		 * square around it and not reach its ends), not those of a part
		 * left out */
		skip = 0;
		if (list[i].kind == LF_WOD_PLACEMENT_BRIDGE)
			(void)lf_terrain_sample_get_bridge(sample, fitted.terrain_x, fitted.terrain_y, NULL, &skip);
		if (list[i].kind == LF_WOD_PLACEMENT_PORT ||
		    (list[i].kind == LF_WOD_PLACEMENT_BRIDGE && prefab->ext_mask != NULL)) {
			dock_bounds(&fitted, prefab, &x0, &x1, &y0, &y1);
			for (y = MAX((gint)floorf(y0), 0); y < MIN((gint)ceilf(y1), TDIM); y++) {
				for (x = MAX((gint)floorf(x0), 0); x < MIN((gint)ceilf(x1), TDIM); x++) {
					if (list[i].kind == LF_WOD_PLACEMENT_BRIDGE ?
					    !span_covers(&fitted, prefab, (gfloat)x + 0.5f, (gfloat)y + 0.5f) ||
					    span_skipped(self, &fitted, prefab, skip, (gfloat)x + 0.5f, (gfloat)y + 0.5f) :
					    !dock_covers(&fitted, prefab, (gfloat)x + 0.5f, (gfloat)y + 0.5f))
						continue;
					mask[y * TDIM + x] = 1;
					any = TRUE;
				}
			}
			continue;
		}
		footprint(&fitted, prefab, &x0, &x1, &y0, &y1);
		for (y = MAX((gint)floorf(y0), 0); y < MIN((gint)ceilf(y1), TDIM); y++) {
			for (x = MAX((gint)floorf(x0), 0); x < MIN((gint)ceilf(x1), TDIM); x++) {
				mask[y * TDIM + x] = 1;
				any = TRUE;
			}
		}
	}
	return any;
}

gfloat
lf_wod_locations_get_ground(
	LfWodLocations       *self,
	const LfWodPlacement *placement,
	LfTerrainSample      *sample
){
	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0.0f);
	g_return_val_if_fail(placement != NULL, 0.0f);
	g_return_val_if_fail(sample != NULL, 0.0f);

	/* docks stand on their water: the sea's surface (TerrainHelper's
	 * ocean elevation, as the water plane is drawn) in a harbour, the
	 * pond's in a basin (the terrain was shaped so and the sample keeps
	 * the level: shape_docks()); a dock the terrain never planned stands
	 * on the sea's level or its ground, whichever is higher */
	if (placement->kind == LF_WOD_PLACEMENT_PORT) {
		gfloat scale;
		gfloat ground;
		gfloat level;

		scale = lf_terrain_sample_get_terrain_scale(sample);
		if (lf_terrain_sample_get_dock_level(sample, placement->terrain_x, placement->terrain_y, &level))
			return level * LF_TERRAIN_MAX_HEIGHT * scale;
		ground = lf_terrain_sample_sample_height(sample, (gfloat)placement->terrain_x / (gfloat)TDIM,
		                                         (gfloat)placement->terrain_y / (gfloat)TDIM);
		return MAX(ground, LF_TERRAIN_OCEAN_ELEVATION * scale);
	}
	/* the wod-bridges unit: a bridge stands on the level its corridor was
	 * levelled to (the river's bed may run under its centre) */
	if (placement->kind == LF_WOD_PLACEMENT_BRIDGE) {
		gfloat level;

		if (lf_terrain_sample_get_bridge(sample, placement->terrain_x, placement->terrain_y, &level, NULL))
			return level * LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(sample);
	}
	return lf_terrain_sample_sample_height(sample, (gfloat)placement->terrain_x / (gfloat)TDIM,
	                                       (gfloat)placement->terrain_y / (gfloat)TDIM);
}

/* ------------------------------------------------------------------ */
/* instantiation                                                      */
/* ------------------------------------------------------------------ */

typedef struct {
	LfWodLocations *self;
	LfScene        *scene;
	LfAssets       *assets;
	LfBlocksFile   *blocks;
	LfBuildOptions  options;
	LfWodStats     *stats;
	const gchar    *scope;
	guint           placement;   /* index in the pixel, for load ids */
	guint32         skip;        /* the wod-bridges unit: top-level objects left out */
	gint            map_x;       /* the pixel, for the interior keys */
	gint            map_y;
} Build;

/* one log line per missing name (the rest only counted) */
static void
report_missing(
	Build       *b,
	const gchar *what,
	const gchar *name,
	const gchar *prefab,
	GError      *error
){
	g_autofree gchar *key = NULL;

	b->stats->missing++;
	key = g_strdup_printf("%s %s", what, name);
	if (g_hash_table_contains(b->self->reported, key)) {
		g_debug("wod-locations: %s: %s left out", prefab, key);
		return;
	}
	g_message("wod-locations: %s: %s left out: %s", prefab, key,
	          error != NULL ? error->message : "not found");
	g_hash_table_add(b->self->reported, g_steal_pointer(&key));
}

static void add_prefab(Build *b, const Prefab *prefab, const LfTransform *parent, guint depth);

/* a classic model (or the replacement or prefab standing for its id) */
static void
add_model(
	Build             *b,
	const Prefab      *prefab,
	guint32            model_id,
	const LfTransform *world
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *id = NULL;
	LfTransform engine;

	lf_transform_from_unity(world, &engine);
	if (lf_scene_geometry_add_static_model(b->scene, model_id, &engine, TRUE, &error) != NULL)
		return;
	id = g_strdup_printf("%u", model_id);
	report_missing(b, "model", id, prefab->name, error);
}

/* a prefab of a mounted bundle by name */
static void
add_named_prefab(
	Build             *b,
	const Prefab      *prefab,
	const gchar       *name,
	const LfTransform *world
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMesh) mesh = NULL;
	LfTransform engine;

	mesh = lf_model_registry_get_named_prefab(lf_assets_get_model_registry(b->assets), name, &error);
	if (mesh == NULL) {
		report_missing(b, "prefab", name, prefab->name, error);
		return;
	}
	lf_transform_from_unity(world, &engine);
	if (!lf_scene_geometry_add_static_mesh(b->scene, mesh, 0, &engine, TRUE, &error))
		report_missing(b, "prefab", name, prefab->name, error);
}

/* a flat standing on its base, sized by the placement's scale */
static void
add_billboard(
	Build             *b,
	const Prefab      *prefab,
	const LfWodObject *o,
	const LfTransform *world
){
	g_autoptr(GError) error = NULL;
	const gfloat zero[3] = { 0.0f, 0.0f, 0.0f };
	gfloat unity[3];
	gfloat engine[3];
	gfloat scale;

	lf_transform_apply(world, zero, unity);
	engine[0] = unity[0];
	engine[1] = unity[1];
	engine[2] = -unity[2];
	/* the height the object's Y axis has after every scale on the way */
	scale = sqrtf(M(world, 0, 1) * M(world, 0, 1) + M(world, 1, 1) * M(world, 1, 1) +
	              M(world, 2, 1) * M(world, 2, 1));
	if (scale <= 0.0f)
		scale = 1.0f;

	/* RMBLayout.AddLight: a light at the top of a TEXTURE.210 flat */
	if (o->record_a == LF_CLIMATE_ARCHIVE_LIGHTS) {
		LfSceneLight light;
		gfloat width;
		gfloat height;

		lf_scene_add_marker(b->scene, LF_SCENE_MARKER_LIGHT, engine);
		if (lf_lighting_describe_flat(LF_LIGHTING_CONTEXT_EXTERIOR, o->record_b, &light) &&
		    lf_assets_get_billboard_size(b->assets, (guint)o->record_a, (guint)o->record_b,
		                                 &width, &height, NULL)) {
			memcpy(light.position, engine, sizeof(light.position));
			light.position[1] += height * scale;
			light.load_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
			lf_scene_add_light(b->scene, &light);
		}
	}
	if (!lf_scene_add_flat_scaled(b->scene, (guint)o->record_a, (guint)o->record_b, engine, scale,
	                              &error))
		report_missing(b, "flat", o->name, prefab->name, error);
}

/* an editor marker: enemies and treasure become spawns, ladders markers */
static gboolean
add_editor(
	Build             *b,
	const LfWodObject *o,
	const LfTransform *world,
	guint              index,
	guint              depth
){
	const gfloat zero[3] = { 0.0f, 0.0f, 0.0f };
	LfSceneSpawn spawn;
	gfloat unity[3];
	gfloat engine[3];

	lf_transform_apply(world, zero, unity);
	engine[0] = unity[0];
	engine[1] = unity[1];
	engine[2] = -unity[2];
	if (o->record_a != LF_CLIMATE_ARCHIVE_EDITOR_FLATS)
		return FALSE;
	switch (o->record_b) {
	case EDITOR_LADDER_BOTTOM:
		lf_scene_add_marker(b->scene, LF_SCENE_MARKER_LADDER_BOTTOM, engine);
		return TRUE;
	case EDITOR_LADDER_TOP:
		lf_scene_add_marker(b->scene, LF_SCENE_MARKER_LADDER_TOP, engine);
		return TRUE;
	case EDITOR_RANDOM_ENEMY:
	case EDITOR_FIXED_ENEMY:
	case EDITOR_RANDOM_TREASURE:
		break;
	default:
		return FALSE;
	}

	memset(&spawn, 0, sizeof(spawn));
	if (o->record_b == EDITOR_RANDOM_TREASURE)
		spawn.kind = LF_SPAWN_KIND_RANDOM_TREASURE;
	else if (o->record_b == EDITOR_FIXED_ENEMY && o->enemy_id >= 0)
		spawn.kind = LF_SPAWN_KIND_FIXED_ENEMY;
	else
		spawn.kind = LF_SPAWN_KIND_RANDOM_ENEMY;
	spawn.load_id = lf_scene_object_make_load_id(b->scope, b->placement, (depth << 16) | index);
	memcpy(spawn.position, engine, sizeof(spawn.position));
	spawn.texture_archive = o->record_a;
	spawn.texture_record = o->record_b;
	spawn.faction_or_mobile_id = (guint16)(o->enemy_id >= 0 ? o->enemy_id : 0);
	/* TeamOverride: a team of LfMobileTeam (0 hostile, 1 the player's
	 * allies, 13 the undead ...), kept when it names one */
	if (o->team >= 0 && o->team <= (gint)LF_MOBILE_TEAM_CITY_WATCH)
		spawn.team_override = (guint8)(o->team + 1);
	lf_scene_add_spawn(b->scene, &spawn);
	b->stats->spawns++;
	return TRUE;
}

/*
 * add_block:
 * An RMB block (World of Daggerfall's farms and docks).  Its building
 * doors lead into the block's interiors as a town's do, through custom
 * interior keys (lf_wod_locations_make_interior_key(): the pixel, the
 * placement, the object, the block and the record, so a save or a
 * script names the same building every time); the editor flats' start
 * and enter markers stay out (they are a town's, not the pixel's).  A
 * door of a record without building data leads nowhere.
 */
static void
add_block(
	Build             *b,
	const Prefab      *prefab,
	const LfWodObject *o,
	guint              object_index,
	const LfTransform *world
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autofree gchar *scope = NULL;
	const gchar *name;
	LfBuildOptions options;
	guint index;
	guint before;
	guint n;
	guint i;

	if (b->blocks == NULL) {
		report_missing(b, "block", o->name, prefab->name, NULL);
		return;
	}
	name = o->name;
	if (!lf_blocks_file_find_block(b->blocks, name, &index)) {
		name = lf_blocks_file_check_name(b->blocks, o->name);
		if (name == NULL || !lf_blocks_file_find_block(b->blocks, name, &index)) {
			report_missing(b, "block", o->name, prefab->name, NULL);
			return;
		}
	}
	block = lf_blocks_file_get_rmb(b->blocks, index, &error);
	if (block == NULL) {
		report_missing(b, "block", o->name, prefab->name, error);
		return;
	}
	options = b->options;
	options.ground = o->ground_plane;
	before = lf_scene_get_object_count(b->scene);
	/* the block's load ids are scoped by its placement and object: one
	 * prefab placed twice in a pixel, or two blocks of one prefab, place
	 * every block at layout (0, 0), so the prefab's scope alone would give
	 * their doors the same ids; both indices are stable across loads */
	scope = g_strdup_printf("%s:%u.%u", b->scope, b->placement, object_index);
	if (!lf_location_builder_add_rmb_placed(b->scene, block, world, scope, LF_RMB_PLACE_DOORS, &options,
	                                        &error)) {
		report_missing(b, "block", o->name, prefab->name, error);
		return;
	}

	/* --- the building doors: into the block's interiors --- */
	n = lf_scene_get_object_count(b->scene);
	for (i = before; i < n; i++) {
		g_autofree gchar *key = NULL;
		const LfBuildingKey *building;
		LfSceneObject *door;

		door = lf_scene_get_object(b->scene, i);
		if (lf_scene_object_get_kind(door) != LF_SCENE_OBJECT_KIND_STATIC_DOOR)
			continue;
		building = lf_scene_object_get_building(door);
		if (building == NULL)
			continue;
		if (lf_interior_builder_get_building_type(block, building->record) < 0) {
			lf_scene_object_set_building(door, NULL);
			continue;
		}
		/* measured without a pixel: nothing names the building */
		if (b->map_x < 0)
			continue;
		key = lf_wod_locations_make_interior_key(b->map_x, b->map_y, b->placement, object_index,
		                                         lf_rmb_block_get_name(block) != NULL ?
		                                         lf_rmb_block_get_name(block) : name,
		                                         building->record);
		lf_scene_object_set_interior(door, key);
		b->stats->doors++;
	}
}

/* every object of @prefab under @parent (Unity space, scene frame) */
static void
add_prefab(
	Build             *b,
	const Prefab      *prefab,
	const LfTransform *parent,
	guint              depth
){
	guint i;

	for (i = 0; i < prefab->objects->len; i++) {
		const LfWodObject *o;
		LfTransform local;
		LfTransform world;
		gboolean placed;
		gint id;

		o = &g_array_index(prefab->objects, LfWodObject, i);
		/* a bridge's part that would run into a town (the terrain left it out) */
		if (depth == 0 && i < 32 && (b->skip & (1u << i)) != 0)
			continue;
		trs_quat(o->position, o->rotation, o->scale, &local);
		lf_transform_multiply(parent, &local, &world);
		placed = TRUE;
		switch (o->kind) {
		case LF_WOD_OBJECT_MODEL:
			add_model(b, prefab, (guint32)o->record_a, &world);
			break;
		case LF_WOD_OBJECT_BILLBOARD:
			add_billboard(b, prefab, o, &world);
			break;
		case LF_WOD_OBJECT_EDITOR:
			placed = add_editor(b, o, &world, i, depth);
			break;
		case LF_WOD_OBJECT_LOCATION: {
			const Prefab *inner;

			inner = find_prefab(b->self, o->name);
			if (inner == NULL) {
				report_missing(b, "location prefab", o->name, prefab->name, NULL);
				placed = FALSE;
			} else if (depth + 1 >= LF_WOD_LOCATIONS_MAX_DEPTH || inner == prefab) {
				g_debug("wod-locations: %s: location prefab %s nests too deep; left out",
				        prefab->name, o->name);
				placed = FALSE;
			} else {
				add_prefab(b, inner, &world, depth + 1);
			}
			break;
		}
		case LF_WOD_OBJECT_PREFAB:
			/* a number is a model id: the model registry finds the
			 * prefab named after it (Daggerfall Expanded Textures'
			 * 45000s) or the ARCH3D model */
			if (parse_int(o->name, &id) && id > 0)
				add_model(b, prefab, (guint32)id, &world);
			else
				add_named_prefab(b, prefab, o->name, &world);
			break;
		case LF_WOD_OBJECT_BLOCK:
			/* the object's index in the outermost prefab names the
			 * block; a nested one adds its depth so keys stay apart */
			add_block(b, prefab, o, (depth << 16) | i, &world);
			break;
		default:
			placed = FALSE;
			break;
		}
		if (placed)
			b->stats->objects[o->kind]++;
	}
}

guint
lf_wod_locations_instantiate(
	LfWodLocations  *self,
	LfScene         *scene,
	LfTerrainSample *sample,
	LfBlocksFile    *blocks,
	LfClimateSeason  season,
	const gfloat    *anchor,
	LfWodStats      *stats
){
	g_autofree guint8 *ribbon = NULL;
	LfTerrainRect rect_store;
	const LfTerrainRect *rect;
	const LfWodPlacement *list;
	LfClimateSettings climate;
	LfWodStats local;
	gint64 start;
	gdouble ms;
	Build b;
	gint map_x;
	gint map_y;
	guint placed;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), 0);
	g_return_val_if_fail(LF_IS_SCENE(scene), 0);
	g_return_val_if_fail(sample != NULL, 0);
	g_return_val_if_fail(anchor != NULL, 0);

	lf_terrain_sample_get_map_pixel(sample, &map_x, &map_y);
	list = lf_wod_locations_get_placements(self, map_x, map_y, &n);
	if (n == 0)
		return 0;

	start = g_get_monotonic_time();
	memset(&local, 0, sizeof(local));
	memset(&b, 0, sizeof(b));
	b.self = self;
	b.scene = scene;
	b.assets = lf_scene_get_assets(scene);
	b.blocks = blocks;
	b.map_x = map_x;
	b.map_y = map_y;
	b.stats = stats != NULL ? stats : &local;
	/* the pixel's climate for texture swaps, as its location is built */
	lf_terrain_sample_get_climate_settings(sample, &climate);
	lf_build_options_from_climate(&b.options, &climate, season);
	b.options.ground = FALSE;
	lf_model_batch_set_climate(lf_scene_get_models(scene), b.options.apply_climate,
	                           b.options.climate, b.options.season);

	rect = sample_rect(sample, &rect_store);
	ribbon = lf_wod_locations_road_ribbon(lf_terrain_sample_get_roads(sample), map_x, map_y);
	placed = 0;
	for (i = 0; i < n; i++) {
		g_autofree gchar *scope = NULL;
		const Prefab *prefab;
		LfWodPlacement fitted;
		LfWodRoadFit fit;
		LfTransform pixel;
		LfTransform to_scene;
		LfTransform world;
		const gfloat no_rotation[3] = { 0.0f, 0.0f, 0.0f };
		gfloat shift[3];

		prefab = find_prefab(self, list[i].prefab);
		if (prefab == NULL) {
			b.stats->unresolved++;
			if (!g_hash_table_contains(self->reported, list[i].prefab)) {
				g_message("wod-locations: %s: no location prefab %s; left out", list[i].source,
				          list[i].prefab);
				g_hash_table_add(self->reported, g_strdup(list[i].prefab));
			}
			continue;
		}
		if (!stands(&list[i], prefab, rect)) {
			b.stats->overlap++;
			continue;
		}

		/* pack gaps: off librefall's roads, or left out (logged once) */
		fit = lf_wod_locations_fit_roads(self, &list[i], ribbon, rect, &fitted);
		/* a dock the terrain moved to the coast stands there */
		if (lf_terrain_sample_get_dock_move(sample, i, &fitted.terrain_x, &fitted.terrain_y))
			b.stats->docks_moved++;
		if (fit != LF_WOD_ROAD_CLEAR) {
			g_autofree gchar *key = NULL;

			if (fit == LF_WOD_ROAD_MOVED)
				b.stats->road_moved++;
			else
				b.stats->road_dropped++;
			key = g_strdup_printf("road %d,%d %u", map_x, map_y, i);
			if (!g_hash_table_contains(self->reported, key)) {
				if (fit == LF_WOD_ROAD_MOVED)
					g_message("wod-locations: %s at %d,%d tile %d,%d moved to %d,%d off a road",
					          list[i].prefab, map_x, map_y, list[i].terrain_x, list[i].terrain_y,
					          fitted.terrain_x, fitted.terrain_y);
				else
					g_message("wod-locations: %s at %d,%d tile %d,%d left out: on a road, no clear "
					          "spot within %d tiles", list[i].prefab, map_x, map_y, list[i].terrain_x,
					          list[i].terrain_y, LF_WOD_LOCATIONS_ROAD_SHIFT);
				g_hash_table_add(self->reported, g_steal_pointer(&key));
			}
			if (fit == LF_WOD_ROAD_DROPPED)
				continue;
		}

		/* the pixel frame, then moved to the scene's anchor (engine Z is
		 * Unity -Z) */
		lf_wod_locations_placement_matrix(&fitted, lf_wod_locations_get_ground(self, &fitted, sample),
		                                  &pixel);
		shift[0] = -anchor[0];
		shift[1] = -anchor[1];
		shift[2] = anchor[2];
		lf_transform_unity_trs(shift, no_rotation, NULL, &to_scene);
		lf_transform_multiply(&to_scene, &pixel, &world);

		scope = g_strdup_printf("wod:%d:%d:%s", map_x, map_y, list[i].prefab);
		b.scope = scope;
		b.placement = i;
		b.skip = 0;
		if (list[i].kind == LF_WOD_PLACEMENT_BRIDGE)
			(void)lf_terrain_sample_get_bridge(sample, fitted.terrain_x, fitted.terrain_y, NULL, &b.skip);
		add_prefab(&b, prefab, &world, 0);
		b.stats->locations++;
		placed++;
	}
	/* pack-behaviours: crop fields of the prefabs placed */
	(void)lf_scene_geometry_lay_crop_fields(scene);
	ms = (gdouble)(g_get_monotonic_time() - start) / 1000.0;
	b.stats->pixels++;
	b.stats->build_ms += ms;
	b.stats->worst_ms = MAX(b.stats->worst_ms, ms);
	return placed;
}

/*
 * lf_wod_locations_build_prefab:
 * One prefab's objects under @unity_world (a Unity-space matrix in the
 * scene's frame), without a pixel: the dock extents are measured so.
 * The building doors get no interior keys (no pixel names them).
 */
gboolean
lf_wod_locations_build_prefab(
	LfWodLocations    *self,
	LfScene           *scene,
	LfBlocksFile      *blocks,
	const gchar       *prefab,
	const LfTransform *unity_world,
	LfWodStats        *stats
){
	const Prefab *found;
	LfWodStats local;
	Build b;

	g_return_val_if_fail(LF_IS_WOD_LOCATIONS(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE(scene), FALSE);
	g_return_val_if_fail(prefab != NULL, FALSE);
	g_return_val_if_fail(unity_world != NULL, FALSE);

	found = find_prefab(self, prefab);
	if (found == NULL)
		return FALSE;
	memset(&local, 0, sizeof(local));
	memset(&b, 0, sizeof(b));
	b.self = self;
	b.scene = scene;
	b.assets = lf_scene_get_assets(scene);
	b.blocks = blocks;
	b.map_x = -1;
	b.map_y = -1;
	b.stats = stats != NULL ? stats : &local;
	lf_build_options_init(&b.options);
	b.options.ground = FALSE;
	b.scope = "wod:measure";
	add_prefab(&b, found, unity_world, 0);
	return TRUE;
}

/* --- the pack-gaps unit: the buildings' interior keys --- */

gchar *
lf_wod_locations_make_interior_key(
	gint         map_x,
	gint         map_y,
	guint        placement,
	guint        object,
	const gchar *block,
	guint        record
){
	g_return_val_if_fail(block != NULL && block[0] != '\0', NULL);
	g_return_val_if_fail(strchr(block, ':') == NULL, NULL);

	return g_strdup_printf("%s:%d,%d:%u.%u:%s:%u", LF_WOD_INTERIOR_PREFIX, map_x, map_y, placement,
	                       object, block, record);
}

gboolean
lf_wod_locations_parse_interior_key(
	const gchar  *key,
	gint         *map_x,
	gint         *map_y,
	guint        *placement,
	guint        *object,
	gchar       **block,
	guint        *record
){
	g_auto(GStrv) parts = NULL;
	g_auto(GStrv) pixel = NULL;
	g_auto(GStrv) where = NULL;
	gint64 x;
	gint64 y;
	guint64 p;
	guint64 o;
	guint64 r;

	g_return_val_if_fail(key != NULL, FALSE);

	/* "wod:X,Y:P.O:BLOCK:R" */
	parts = g_strsplit(key, ":", -1);
	if (g_strv_length(parts) != 5 || strcmp(parts[0], LF_WOD_INTERIOR_PREFIX) != 0 ||
	    parts[3][0] == '\0')
		return FALSE;
	pixel = g_strsplit(parts[1], ",", -1);
	where = g_strsplit(parts[2], ".", -1);
	if (g_strv_length(pixel) != 2 || g_strv_length(where) != 2 ||
	    !g_ascii_string_to_signed(pixel[0], 10, 0, MAP_WIDTH - 1, &x, NULL) ||
	    !g_ascii_string_to_signed(pixel[1], 10, 0, MAP_HEIGHT - 1, &y, NULL) ||
	    !g_ascii_string_to_unsigned(where[0], 10, 0, G_MAXUINT, &p, NULL) ||
	    !g_ascii_string_to_unsigned(where[1], 10, 0, G_MAXUINT, &o, NULL) ||
	    !g_ascii_string_to_unsigned(parts[4], 10, 0, 0xffff, &r, NULL))
		return FALSE;
	if (map_x != NULL)
		*map_x = (gint)x;
	if (map_y != NULL)
		*map_y = (gint)y;
	if (placement != NULL)
		*placement = (guint)p;
	if (object != NULL)
		*object = (guint)o;
	if (block != NULL)
		*block = g_strdup(parts[3]);
	if (record != NULL)
		*record = (guint)r;
	return TRUE;
}
