/*
 * lf-mw-nif.c - Morrowind NetImmerse (NIF 4.0.0.2) files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Written from the public NifTools file format description (nif.xml)
 * for version 4.0.0.2; nothing here is ported from another engine.
 *
 * A NIF has no per-block sizes, so every block type must be known and
 * read exactly.  Structure:
 *
 *   - Ctx wraps the bounds-checked cursor; need() refuses any count
 *     that the remaining bytes cannot hold before allocating for it.
 *   - Base readers (object_net, av_object, node, geometry, time
 *     controller, key groups) mirror the class hierarchy of nif.xml.
 *   - block_types[] maps each type name to its reader and kind.
 *   - After the blocks and roots are read, check_refs() proves every
 *     reference is -1 or a valid block index; the mesh and animation
 *     builders rely on that.
 *
 * In 4.0.0.2 a "bool" is 32 bits, NiObjectNET has a single extra data
 * reference, NiAVObject stores a velocity, and controllers keep their
 * data directly (no interpolators).
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"
#include "mw/lf-mw-nif-private.h"

#include <string.h>

#define NIF_HEADER_PREFIX "NetImmerse File Format"
#define NIF_MAX_HEADER_LINE (128u)
#define NIF_MAX_BV_DEPTH (8u)

G_DEFINE_ENUM_TYPE(LfMwKeyType, lf_mw_key_type,
	G_DEFINE_ENUM_VALUE(LF_MW_KEY_TYPE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_MW_KEY_TYPE_LINEAR, "linear"),
	G_DEFINE_ENUM_VALUE(LF_MW_KEY_TYPE_QUADRATIC, "quadratic"),
	G_DEFINE_ENUM_VALUE(LF_MW_KEY_TYPE_TBC, "tbc"),
	G_DEFINE_ENUM_VALUE(LF_MW_KEY_TYPE_XYZ_ROTATION, "xyz-rotation"),
	G_DEFINE_ENUM_VALUE(LF_MW_KEY_TYPE_CONSTANT, "constant"))

struct _LfMwNif {
	GObject   parent_instance;

	gchar    *label;
	guint     n_blocks;
	NifBlock *blocks;
	GArray   *roots;   /* gint32 */
};

G_DEFINE_FINAL_TYPE(LfMwNif, lf_mw_nif, G_TYPE_OBJECT)

/* --- block storage --- */

static void
key_group_clear(NifKeyGroup *group)
{
	g_clear_pointer(&group->keys, g_array_unref);
}

static void
block_clear(NifBlock *b)
{
	guint i;

	g_free(b->type_name);
	g_free(b->name);
	g_clear_pointer(&b->properties, g_array_unref);
	g_clear_pointer(&b->children, g_array_unref);
	g_clear_pointer(&b->effects, g_array_unref);
	if (b->geom != NULL) {
		g_free(b->geom->vertices);
		g_free(b->geom->normals);
		g_free(b->geom->colors);
		g_free(b->geom->uvs);
		g_free(b->geom->triangles);
		g_free(b->geom);
	}
	g_free(b->file_name);
	g_clear_pointer(&b->px_data, g_bytes_unref);
	g_clear_pointer(&b->palette_data, g_bytes_unref);
	g_clear_pointer(&b->bones, g_array_unref);
	if (b->skin_info != NULL) {
		for (i = 0; i < b->skin_info->n_bones; i++) {
			g_free(b->skin_info->bones[i].vertices);
			g_free(b->skin_info->bones[i].weights);
		}
		g_free(b->skin_info->bones);
		g_free(b->skin_info);
	}
	if (b->keyframe != NULL) {
		g_clear_pointer(&b->keyframe->rotations, g_array_unref);
		for (i = 0; i < 3; i++)
			key_group_clear(&b->keyframe->xyz[i]);
		key_group_clear(&b->keyframe->translations);
		key_group_clear(&b->keyframe->scales);
		g_free(b->keyframe);
	}
	if (b->text_keys != NULL) {
		for (i = 0; i < b->text_keys->len; i++)
			g_free(g_array_index(b->text_keys, NifTextKey, i).text);
		g_array_unref(b->text_keys);
	}
	g_free(b->string_value);
	if (b->float_keys != NULL) {
		key_group_clear(b->float_keys);
		g_free(b->float_keys);
	}
	if (b->uv_groups != NULL) {
		for (i = 0; i < 4; i++)
			key_group_clear(&b->uv_groups[i]);
		g_free(b->uv_groups);
	}
	g_clear_pointer(&b->vis_keys, g_array_unref);
	for (i = 0; i < b->n_morphs; i++) {
		key_group_clear(&b->morphs[i].weights);
		g_free(b->morphs[i].offsets);
	}
	g_free(b->morphs);
	g_free(b->emitter);
}

static void
lf_mw_nif_finalize(GObject *object)
{
	LfMwNif *self;
	guint i;

	self = LF_MW_NIF(object);
	for (i = 0; i < self->n_blocks; i++)
		block_clear(&self->blocks[i]);
	g_free(self->blocks);
	g_clear_pointer(&self->roots, g_array_unref);
	g_free(self->label);

	G_OBJECT_CLASS(lf_mw_nif_parent_class)->finalize(object);
}

static void
lf_mw_nif_class_init(LfMwNifClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_mw_nif_finalize;
}

static void
lf_mw_nif_init(LfMwNif *self)
{
	self->roots = g_array_new(FALSE, FALSE, sizeof(gint32));
}

/* --- reading context --- */

typedef struct {
	LfBinReader   r;
	const gchar  *label;
	guint         block;
	const gchar  *type;
	GError      **error;
	gboolean      failed;
} Ctx;

static gboolean
ok(Ctx *c)
{
	return !c->failed && lf_bin_reader_ok(&c->r);
}

G_GNUC_PRINTF(2, 3)
static gboolean
fail(
	Ctx         *c,
	const gchar *format,
	...
){
	va_list args;
	g_autofree gchar *message = NULL;

	if (c->failed)
		return FALSE;
	c->failed = TRUE;
	va_start(args, format);
	message = g_strdup_vprintf(format, args);
	va_end(args);
	g_set_error(c->error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: block %u (%s): %s",
	            c->label, c->block, c->type != NULL ? c->type : "?", message);
	return FALSE;
}

/* refuses @count elements of @size bytes when they cannot all be there */
static gboolean
need(
	Ctx   *c,
	guint64 count,
	gsize  size
){
	if (!ok(c))
		return FALSE;
	if (count * (guint64)size > (guint64)lf_bin_reader_remaining(&c->r))
		return fail(c, "%" G_GUINT64_FORMAT " entries of %" G_GSIZE_FORMAT
		            " bytes run past the end of the file", count, size);
	return TRUE;
}

static gint32
read_ref(Ctx *c)
{
	return lf_bin_reader_i32(&c->r);
}

static gboolean
read_bool(Ctx *c)
{
	return lf_bin_reader_u32(&c->r) != 0;
}

static void
read_floats(
	Ctx    *c,
	gfloat *out,
	guint   n
){
	guint i;

	for (i = 0; i < n; i++)
		out[i] = lf_bin_reader_f32(&c->r);
}

static void
skip(
	Ctx   *c,
	gsize  bytes
){
	lf_bin_reader_skip(&c->r, bytes);
}

/* a NIF string: 32-bit length and the characters, no terminator */
static gchar *
read_string(Ctx *c)
{
	guint32 len;
	const guint8 *bytes;
	g_autofree gchar *raw = NULL;

	len = lf_bin_reader_u32(&c->r);
	if (!need(c, len, 1))
		return NULL;
	bytes = lf_bin_reader_bytes(&c->r, len);
	if (bytes == NULL)
		return NULL;
	raw = g_strndup((const gchar *)bytes, len);
	return g_utf8_make_valid(raw, -1);
}

static GArray *
read_refs(Ctx *c)
{
	GArray *refs;
	guint32 n;
	guint32 i;

	refs = g_array_new(FALSE, FALSE, sizeof(gint32));
	n = lf_bin_reader_u32(&c->r);
	if (!need(c, n, 4))
		return refs;
	for (i = 0; i < n; i++) {
		gint32 ref;

		ref = read_ref(c);
		g_array_append_val(refs, ref);
	}
	return refs;
}

/* --- base classes --- */

static void
object_net(
	Ctx      *c,
	NifBlock *b
){
	b->name = read_string(c);
	b->extra_data = read_ref(c);
	b->controller = read_ref(c);
}

/* object_net plus the 16-bit flags every 4.0 property starts with */
static void
property(
	Ctx      *c,
	NifBlock *b
){
	object_net(c, b);
	b->flags = lf_bin_reader_u16(&c->r);
}

static gboolean
bounding_volume(
	Ctx   *c,
	guint  depth
){
	guint32 type;

	if (depth > NIF_MAX_BV_DEPTH)
		return fail(c, "bounding volumes nested too deep");

	type = lf_bin_reader_u32(&c->r);
	switch (type) {
	case 0:   /* sphere: center, radius */
		skip(c, 16);
		break;
	case 1:   /* box: center, three axes, extents */
		skip(c, 60);
		break;
	case 2:   /* capsule: center, origin, extent, radius */
		skip(c, 32);
		break;
	case 4: { /* union */
		guint32 n;
		guint32 i;

		n = lf_bin_reader_u32(&c->r);
		if (!need(c, n, 4))
			return FALSE;
		for (i = 0; i < n && ok(c); i++) {
			if (!bounding_volume(c, depth + 1))
				return FALSE;
		}
		break;
	}
	case 5:   /* half space: plane, center */
		skip(c, 28);
		break;
	default:
		return fail(c, "unknown bounding volume type %u", type);
	}
	return ok(c);
}

static gboolean
av_object(
	Ctx      *c,
	NifBlock *b
){
	object_net(c, b);
	b->flags = lf_bin_reader_u16(&c->r);
	read_floats(c, b->translation, 3);
	read_floats(c, b->rotation, 9);
	b->scale = lf_bin_reader_f32(&c->r);
	skip(c, 12);  /* velocity */
	b->properties = read_refs(c);
	if (read_bool(c))
		return bounding_volume(c, 0);
	return ok(c);
}

static gboolean
node(
	Ctx      *c,
	NifBlock *b
){
	if (!av_object(c, b))
		return FALSE;
	b->children = read_refs(c);
	b->effects = read_refs(c);
	return ok(c);
}

static gboolean
switch_node(
	Ctx      *c,
	NifBlock *b
){
	if (!node(c, b))
		return FALSE;
	lf_bin_reader_u32(&c->r);  /* index of the active child */
	return ok(c);
}

static gboolean
lod_node(
	Ctx      *c,
	NifBlock *b
){
	guint32 n;

	if (!switch_node(c, b))
		return FALSE;
	skip(c, 12);  /* LOD center */
	n = lf_bin_reader_u32(&c->r);
	if (!need(c, n, 8))
		return FALSE;
	skip(c, (gsize)n * 8);  /* near and far extents per level */
	return ok(c);
}

static gboolean
sort_adjust_node(
	Ctx      *c,
	NifBlock *b
){
	if (!node(c, b))
		return FALSE;
	lf_bin_reader_u32(&c->r);  /* sorting mode */
	read_ref(c);               /* accumulator */
	return ok(c);
}

static gboolean
geometry(
	Ctx      *c,
	NifBlock *b
){
	if (!av_object(c, b))
		return FALSE;
	b->data = read_ref(c);
	b->skin = read_ref(c);
	return ok(c);
}

/* --- geometry data --- */

static gboolean
geometry_data(
	Ctx      *c,
	NifBlock *b
){
	NifGeomData *g;
	guint16 n;
	guint16 data_flags;

	g = g_new0(NifGeomData, 1);
	b->geom = g;
	n = lf_bin_reader_u16(&c->r);
	g->n_vertices = n;

	if (read_bool(c)) {
		if (!need(c, n, 12))
			return FALSE;
		g->vertices = g_new(gfloat, (gsize)n * 3);
		read_floats(c, g->vertices, (guint)n * 3);
	}
	if (read_bool(c)) {
		if (!need(c, n, 12))
			return FALSE;
		g->normals = g_new(gfloat, (gsize)n * 3);
		read_floats(c, g->normals, (guint)n * 3);
	}
	read_floats(c, g->center, 3);
	g->radius = lf_bin_reader_f32(&c->r);
	if (read_bool(c)) {
		if (!need(c, n, 16))
			return FALSE;
		g->colors = g_new(gfloat, (gsize)n * 4);
		read_floats(c, g->colors, (guint)n * 4);
	}

	/* the low six bits count the UV sets; "has UV" is informational */
	data_flags = lf_bin_reader_u16(&c->r);
	read_bool(c);
	g->n_uv_sets = data_flags & 63;
	if (g->n_uv_sets > 0) {
		if (!need(c, (guint64)g->n_uv_sets * n, 8))
			return FALSE;
		g->uvs = g_new(gfloat, (gsize)g->n_uv_sets * n * 2);
		read_floats(c, g->uvs, g->n_uv_sets * (guint)n * 2);
	}
	return ok(c);
}

static gboolean
tri_shape_data(
	Ctx      *c,
	NifBlock *b
){
	NifGeomData *g;
	guint16 n_tris;
	guint16 n_groups;
	guint i;

	if (!geometry_data(c, b))
		return FALSE;
	g = b->geom;
	n_tris = lf_bin_reader_u16(&c->r);
	lf_bin_reader_u32(&c->r);  /* number of triangle points */
	if (!need(c, n_tris, 6))
		return FALSE;
	g->n_triangles = n_tris;
	g->triangles = g_new(guint16, (gsize)n_tris * 3);
	for (i = 0; i < (guint)n_tris * 3; i++)
		g->triangles[i] = lf_bin_reader_u16(&c->r);

	/* match groups: vertices sharing a position, not needed to draw */
	n_groups = lf_bin_reader_u16(&c->r);
	for (i = 0; i < n_groups && ok(c); i++) {
		guint16 k;

		k = lf_bin_reader_u16(&c->r);
		if (!need(c, k, 2))
			return FALSE;
		skip(c, (gsize)k * 2);
	}
	return ok(c);
}

/*
 * tri_strips_data:
 * Reads the strips and converts them to a triangle list: triangle i of
 * a strip is (p[i], p[i+1], p[i+2]) with every odd triangle flipped to
 * keep the winding, and degenerate triangles (used to join strips) are
 * dropped.
 */
static gboolean
tri_strips_data(
	Ctx      *c,
	NifBlock *b
){
	NifGeomData *g;
	guint16 n_strips;
	g_autofree guint16 *lengths = NULL;
	GArray *tris;
	guint s;

	if (!geometry_data(c, b))
		return FALSE;
	g = b->geom;
	lf_bin_reader_u16(&c->r);  /* triangle count, recomputed below */
	n_strips = lf_bin_reader_u16(&c->r);
	if (!need(c, n_strips, 2))
		return FALSE;
	lengths = g_new(guint16, n_strips > 0 ? n_strips : 1);
	for (s = 0; s < n_strips; s++)
		lengths[s] = lf_bin_reader_u16(&c->r);

	tris = g_array_new(FALSE, FALSE, sizeof(guint16));
	for (s = 0; s < n_strips && ok(c); s++) {
		g_autofree guint16 *points = NULL;
		guint i;

		if (!need(c, lengths[s], 2))
			break;
		points = g_new(guint16, lengths[s] > 0 ? lengths[s] : 1);
		for (i = 0; i < lengths[s]; i++)
			points[i] = lf_bin_reader_u16(&c->r);
		for (i = 0; i + 2 < lengths[s]; i++) {
			guint16 a = points[i];
			guint16 bb = points[i + 1];
			guint16 cc = points[i + 2];

			if (a == bb || bb == cc || a == cc)
				continue;
			if ((i & 1) != 0) {
				guint16 t = bb;

				bb = cc;
				cc = t;
			}
			g_array_append_val(tris, a);
			g_array_append_val(tris, bb);
			g_array_append_val(tris, cc);
		}
	}
	g->n_triangles = tris->len / 3;
	g->triangles = (guint16 *)g_array_free(tris, FALSE);
	return ok(c);
}

static gboolean
particles_data(
	Ctx      *c,
	NifBlock *b
){
	if (!geometry_data(c, b))
		return FALSE;
	lf_bin_reader_u16(&c->r);  /* particle count */
	lf_bin_reader_f32(&c->r);  /* particle radius */
	lf_bin_reader_u16(&c->r);  /* active count */
	if (read_bool(c)) {
		if (!need(c, b->geom->n_vertices, 4))
			return FALSE;
		skip(c, (gsize)b->geom->n_vertices * 4);
	}
	return ok(c);
}

static gboolean
rotating_particles_data(
	Ctx      *c,
	NifBlock *b
){
	if (!particles_data(c, b))
		return FALSE;
	if (read_bool(c)) {
		if (!need(c, b->geom->n_vertices, 16))
			return FALSE;
		skip(c, (gsize)b->geom->n_vertices * 16);
	}
	return ok(c);
}

static gboolean
lines_data(
	Ctx      *c,
	NifBlock *b
){
	if (!geometry_data(c, b))
		return FALSE;
	if (!need(c, b->geom->n_vertices, 4))
		return FALSE;
	skip(c, (gsize)b->geom->n_vertices * 4);  /* 32-bit connection flags */
	return ok(c);
}

/* --- properties --- */

static void
tex_desc(
	Ctx        *c,
	NifTexDesc *d
){
	d->present = TRUE;
	d->source = read_ref(c);
	d->clamp_mode = lf_bin_reader_u32(&c->r);
	d->filter_mode = lf_bin_reader_u32(&c->r);
	d->uv_set = lf_bin_reader_u32(&c->r);
	skip(c, 6);  /* PS2 L, PS2 K, unknown */
}

static gboolean
texturing_property(
	Ctx      *c,
	NifBlock *b
){
	guint32 count;
	guint slot;

	property(c, b);
	b->apply_mode = lf_bin_reader_u32(&c->r);
	count = lf_bin_reader_u32(&c->r);

	/* base, dark, detail, gloss, glow, bump; the bump map adds its
	 * luma scale, offset and a 2x2 matrix */
	for (slot = NIF_TEX_BASE; slot <= NIF_TEX_BUMP && ok(c); slot++) {
		if (!read_bool(c))
			continue;
		tex_desc(c, &b->textures[slot]);
		if (slot == NIF_TEX_BUMP)
			skip(c, 24);
	}
	/* decal k exists when the texture count reaches 7 + k */
	for (slot = NIF_TEX_DECAL0; slot <= NIF_TEX_DECAL3 && ok(c); slot++) {
		if (count < 7 + (slot - NIF_TEX_DECAL0))
			break;
		if (read_bool(c))
			tex_desc(c, &b->textures[slot]);
	}
	return ok(c);
}

static gboolean
source_texture(
	Ctx      *c,
	NifBlock *b
){
	object_net(c, b);
	b->pixel_data = -1;
	b->external = lf_bin_reader_u8(&c->r) != 0;
	if (b->external) {
		b->file_name = read_string(c);
	} else {
		lf_bin_reader_u8(&c->r);
		b->pixel_data = read_ref(c);
	}
	skip(c, 12);  /* pixel layout, mipmaps, alpha format */
	lf_bin_reader_u8(&c->r);  /* is static */
	return ok(c);
}

static gboolean
material_property(
	Ctx      *c,
	NifBlock *b
){
	property(c, b);
	read_floats(c, b->ambient, 3);
	read_floats(c, b->diffuse, 3);
	read_floats(c, b->specular, 3);
	read_floats(c, b->emissive, 3);
	b->glossiness = lf_bin_reader_f32(&c->r);
	b->alpha = lf_bin_reader_f32(&c->r);
	return ok(c);
}

static gboolean
alpha_property(
	Ctx      *c,
	NifBlock *b
){
	property(c, b);
	b->threshold = lf_bin_reader_u8(&c->r);
	return ok(c);
}

static gboolean
vertex_color_property(
	Ctx      *c,
	NifBlock *b
){
	property(c, b);
	b->apply_mode = lf_bin_reader_u32(&c->r);  /* vertex mode */
	lf_bin_reader_u32(&c->r);                  /* lighting mode */
	return ok(c);
}

static gboolean
flags_property(
	Ctx      *c,
	NifBlock *b
){
	property(c, b);
	return ok(c);
}

static gboolean
stencil_property(
	Ctx      *c,
	NifBlock *b
){
	property(c, b);
	lf_bin_reader_u8(&c->r);  /* enabled */
	skip(c, 28);              /* function, ref, mask, fail, z fail, pass, draw mode */
	b->apply_mode = 0;
	return ok(c);
}

static gboolean
fog_property(
	Ctx      *c,
	NifBlock *b
){
	property(c, b);
	skip(c, 16);  /* depth, colour */
	return ok(c);
}

/* --- textures --- */

static gboolean
pixel_data(
	Ctx      *c,
	NifBlock *b
){
	guint32 n_mips;
	guint32 n_pixels;
	guint32 first[3];
	gsize at;
	guint i;

	b->px_format = lf_bin_reader_u32(&c->r);
	for (i = 0; i < 4; i++)
		b->px_masks[i] = lf_bin_reader_u32(&c->r);
	b->px_bpp = lf_bin_reader_u32(&c->r);
	skip(c, 8);                /* fast compare */
	b->px_palette = read_ref(c);
	n_mips = lf_bin_reader_u32(&c->r);
	lf_bin_reader_u32(&c->r);  /* bytes per pixel */
	if (!need(c, n_mips, 12))
		return FALSE;
	/* the first level: width, height, offset into the pixels */
	first[0] = first[1] = first[2] = 0;
	for (i = 0; i < n_mips; i++) {
		guint32 w = lf_bin_reader_u32(&c->r);
		guint32 h = lf_bin_reader_u32(&c->r);
		guint32 o = lf_bin_reader_u32(&c->r);

		if (i == 0) {
			first[0] = w;
			first[1] = h;
			first[2] = o;
		}
	}
	n_pixels = lf_bin_reader_u32(&c->r);
	if (!need(c, n_pixels, 1))
		return FALSE;
	at = c->r.pos;
	skip(c, n_pixels);
	if (!ok(c))
		return FALSE;
	/* keep the first mip's bytes when they lie inside the pixels */
	b->px_width = first[0];
	b->px_height = first[1];
	if (n_mips > 0 && first[2] <= n_pixels)
		b->px_data = g_bytes_new(c->r.data + at + first[2], (gsize)n_pixels - first[2]);
	return TRUE;
}

static gboolean
palette(
	Ctx      *c,
	NifBlock *b
){
	guint32 n;
	gsize at;

	lf_bin_reader_u8(&c->r);
	n = lf_bin_reader_u32(&c->r);
	if (!need(c, n, 4))
		return FALSE;
	at = c->r.pos;
	skip(c, (gsize)n * 4);
	if (!ok(c))
		return FALSE;
	b->palette_data = g_bytes_new(c->r.data + at, (gsize)n * 4);
	return TRUE;
}

/* --- extra data --- */

static gboolean
string_extra(
	Ctx      *c,
	NifBlock *b
){
	b->next_extra = read_ref(c);
	lf_bin_reader_u32(&c->r);  /* bytes remaining */
	b->string_value = read_string(c);
	return ok(c);
}

static gboolean
text_key_extra(
	Ctx      *c,
	NifBlock *b
){
	guint32 n;
	guint32 i;

	b->next_extra = read_ref(c);
	lf_bin_reader_u32(&c->r);
	n = lf_bin_reader_u32(&c->r);
	if (!need(c, n, 8))
		return FALSE;
	b->text_keys = g_array_new(FALSE, TRUE, sizeof(NifTextKey));
	for (i = 0; i < n && ok(c); i++) {
		NifTextKey key;

		key.time = lf_bin_reader_f32(&c->r);
		key.text = read_string(c);
		if (key.text == NULL)
			return fail(c, "text key %u cut short", i);
		g_array_append_val(b->text_keys, key);
	}
	return ok(c);
}

static gboolean
vert_weights_extra(
	Ctx      *c,
	NifBlock *b
){
	guint16 n;

	b->next_extra = read_ref(c);
	lf_bin_reader_u32(&c->r);
	n = lf_bin_reader_u16(&c->r);
	if (!need(c, n, 4))
		return FALSE;
	skip(c, (gsize)n * 4);
	return ok(c);
}

static gboolean
sequence_helper(
	Ctx      *c,
	NifBlock *b
){
	object_net(c, b);
	return ok(c);
}

/* --- keys --- */

static gboolean
key_type_valid(guint32 type)
{
	return type == LF_MW_KEY_TYPE_LINEAR || type == LF_MW_KEY_TYPE_QUADRATIC ||
	       type == LF_MW_KEY_TYPE_TBC || type == LF_MW_KEY_TYPE_CONSTANT;
}

/* Key<T>: time, value, tangents (quadratic) or TBC */
static void
read_key(
	Ctx     *c,
	NifKey  *key,
	guint    ncomp,
	guint32  type
){
	memset(key, 0, sizeof *key);
	key->time = lf_bin_reader_f32(&c->r);
	read_floats(c, key->value, ncomp);
	if (type == LF_MW_KEY_TYPE_QUADRATIC) {
		read_floats(c, key->forward, ncomp);
		read_floats(c, key->backward, ncomp);
	} else if (type == LF_MW_KEY_TYPE_TBC) {
		read_floats(c, key->tbc, 3);
	}
}

/* KeyGroup<T>: count, interpolation (when keys exist), keys */
static gboolean
key_group(
	Ctx         *c,
	NifKeyGroup *group,
	guint        ncomp
){
	guint32 n;
	guint32 i;

	n = lf_bin_reader_u32(&c->r);
	if (n == 0)
		return ok(c);
	group->interpolation = lf_bin_reader_u32(&c->r);
	if (!key_type_valid(group->interpolation))
		return fail(c, "unknown key type %u", group->interpolation);
	if (!need(c, n, 4 * (1 + ncomp)))
		return FALSE;
	group->keys = g_array_sized_new(FALSE, TRUE, sizeof(NifKey), n);
	for (i = 0; i < n && ok(c); i++) {
		NifKey key;

		read_key(c, &key, ncomp, group->interpolation);
		g_array_append_val(group->keys, key);
	}
	return ok(c);
}

static gboolean
keyframe_data(
	Ctx      *c,
	NifBlock *b
){
	NifKeyframe *k;
	guint32 n_rot;

	k = g_new0(NifKeyframe, 1);
	b->keyframe = k;

	n_rot = lf_bin_reader_u32(&c->r);
	if (n_rot > 0) {
		k->rotation_type = lf_bin_reader_u32(&c->r);
		if (k->rotation_type == LF_MW_KEY_TYPE_XYZ_ROTATION) {
			guint axis;

			lf_bin_reader_f32(&c->r);  /* axis order */
			for (axis = 0; axis < 3 && ok(c); axis++) {
				if (!key_group(c, &k->xyz[axis], 1))
					return FALSE;
			}
		} else {
			guint32 i;

			if (!key_type_valid(k->rotation_type))
				return fail(c, "unknown rotation key type %u", k->rotation_type);
			if (!need(c, n_rot, 20))
				return FALSE;
			k->rotations = g_array_sized_new(FALSE, TRUE, sizeof(NifKey), n_rot);
			for (i = 0; i < n_rot && ok(c); i++) {
				NifKey key;

				/* quaternion keys carry TBC but never tangents */
				memset(&key, 0, sizeof key);
				key.time = lf_bin_reader_f32(&c->r);
				read_floats(c, key.value, 4);
				if (k->rotation_type == LF_MW_KEY_TYPE_TBC)
					read_floats(c, key.tbc, 3);
				g_array_append_val(k->rotations, key);
			}
		}
	}
	if (!key_group(c, &k->translations, 3))
		return FALSE;
	return key_group(c, &k->scales, 1);
}

/* NiFloatData, NiPosData, NiColorData: one key group (gaps G8: kept for
 * the alpha, material colour and particle colour controllers) */
static gboolean
keep_group(
	Ctx      *c,
	NifBlock *b,
	guint     ncomp
){
	if (b->float_keys == NULL)
		b->float_keys = g_new0(NifKeyGroup, 1);
	b->key_comps = ncomp;
	return key_group(c, b->float_keys, ncomp);
}

static gboolean
float_data(
	Ctx      *c,
	NifBlock *b
){
	return keep_group(c, b, 1);
}

static gboolean
pos_data(
	Ctx      *c,
	NifBlock *b
){
	return keep_group(c, b, 3);
}

static gboolean
color_data(
	Ctx      *c,
	NifBlock *b
){
	return keep_group(c, b, 4);
}

/* NiUVData: four float groups (u, v offsets, u, v tilings) */
static gboolean
uv_data(
	Ctx      *c,
	NifBlock *b
){
	guint i;

	b->uv_groups = g_new0(NifKeyGroup, 4);
	for (i = 0; i < 4 && ok(c); i++) {
		if (!key_group(c, &b->uv_groups[i], 1))
			return FALSE;
	}
	return ok(c);
}

static gboolean
vis_data(
	Ctx      *c,
	NifBlock *b
){
	guint32 n;
	guint32 i;

	n = lf_bin_reader_u32(&c->r);
	if (!need(c, n, 5))
		return FALSE;
	b->vis_keys = g_array_sized_new(FALSE, TRUE, sizeof(NifVisKey), n);
	for (i = 0; i < n && ok(c); i++) {
		NifVisKey key;

		key.time = lf_bin_reader_f32(&c->r);
		key.visible = lf_bin_reader_u8(&c->r) != 0;
		g_array_append_val(b->vis_keys, key);
	}
	return ok(c);
}

static gboolean
morph_data(
	Ctx      *c,
	NifBlock *b
){
	guint32 n_morphs;
	guint32 n_vertices;
	guint32 m;

	n_morphs = lf_bin_reader_u32(&c->r);
	n_vertices = lf_bin_reader_u32(&c->r);
	b->morph_relative = lf_bin_reader_u8(&c->r) != 0;
	if (!need(c, n_morphs, 8))
		return FALSE;
	if (n_vertices > 65535)
		return fail(c, "a morph of %u vertices", n_vertices);
	b->morphs = g_new0(NifMorph, MAX(n_morphs, 1u));
	b->morph_vertices = n_vertices;
	for (m = 0; m < n_morphs && ok(c); m++) {
		NifMorph *morph = &b->morphs[m];
		guint32 n_keys;
		guint32 type;
		guint32 i;

		b->n_morphs = m + 1;
		n_keys = lf_bin_reader_u32(&c->r);
		type = lf_bin_reader_u32(&c->r);
		if (n_keys > 0 && !key_type_valid(type))
			return fail(c, "unknown morph key type %u", type);
		if (!need(c, n_keys, 8))
			return FALSE;
		morph->weights.interpolation = type;
		morph->weights.keys = g_array_sized_new(FALSE, TRUE, sizeof(NifKey), n_keys);
		for (i = 0; i < n_keys && ok(c); i++) {
			NifKey key;

			read_key(c, &key, 1, type);
			g_array_append_val(morph->weights.keys, key);
		}
		if (!need(c, n_vertices, 12))
			return FALSE;
		morph->offsets = g_new(gfloat, (gsize)n_vertices * 3 + 1);
		read_floats(c, morph->offsets, n_vertices * 3);
	}
	return ok(c);
}

/* --- controllers --- */

static void
time_controller(
	Ctx      *c,
	NifBlock *b
){
	b->next_controller = read_ref(c);
	b->flags = lf_bin_reader_u16(&c->r);
	b->frequency = lf_bin_reader_f32(&c->r);
	b->phase = lf_bin_reader_f32(&c->r);
	b->start_time = lf_bin_reader_f32(&c->r);
	b->stop_time = lf_bin_reader_f32(&c->r);
	b->target = read_ref(c);
}

/* keyframe, visibility, alpha, material colour, roll, light colour */
static gboolean
data_controller(
	Ctx      *c,
	NifBlock *b
){
	time_controller(c, b);
	b->data = read_ref(c);
	return ok(c);
}

static gboolean
uv_controller(
	Ctx      *c,
	NifBlock *b
){
	time_controller(c, b);
	lf_bin_reader_u16(&c->r);
	b->data = read_ref(c);
	return ok(c);
}

static gboolean
path_controller(
	Ctx      *c,
	NifBlock *b
){
	time_controller(c, b);
	lf_bin_reader_i32(&c->r);  /* bank direction */
	skip(c, 8);                /* max bank angle, smoothing */
	lf_bin_reader_i16(&c->r);  /* follow axis */
	b->data = read_ref(c);     /* path data */
	read_ref(c);               /* percent data */
	return ok(c);
}

static gboolean
geom_morpher_controller(
	Ctx      *c,
	NifBlock *b
){
	time_controller(c, b);
	b->data = read_ref(c);
	lf_bin_reader_u8(&c->r);  /* always update */
	return ok(c);
}

static gboolean
look_at_controller(
	Ctx      *c,
	NifBlock *b
){
	time_controller(c, b);
	read_ref(c);
	return ok(c);
}

static gboolean
flip_controller(
	Ctx      *c,
	NifBlock *b
){
	guint32 n;

	time_controller(c, b);
	lf_bin_reader_u32(&c->r);  /* texture slot */
	skip(c, 8);                /* accumulated time, delta */
	n = lf_bin_reader_u32(&c->r);
	if (!need(c, n, 4))
		return FALSE;
	skip(c, (gsize)n * 4);     /* the source textures */
	return ok(c);
}

/*
 * particle_system_controller:
 * NiParticleSystemController and NiBSPArrayController: emitter
 * parameters, the particle records, and the modifier references.
 */
static gboolean
particle_system_controller(
	Ctx      *c,
	NifBlock *b
){
	guint16 n_particles;
	NifEmitter *e;

	time_controller(c, b);
	/* gaps G8: the emitter is kept for the particle effects */
	e = g_new0(NifEmitter, 1);
	b->emitter = e;
	e->speed = lf_bin_reader_f32(&c->r);
	e->speed_variation = lf_bin_reader_f32(&c->r);
	e->declination = lf_bin_reader_f32(&c->r);
	e->declination_variation = lf_bin_reader_f32(&c->r);
	e->planar_angle = lf_bin_reader_f32(&c->r);
	e->planar_angle_variation = lf_bin_reader_f32(&c->r);
	read_floats(c, e->initial_normal, 3);
	read_floats(c, e->initial_color, 4);
	e->initial_size = lf_bin_reader_f32(&c->r);
	e->emit_start = lf_bin_reader_f32(&c->r);
	e->emit_stop = lf_bin_reader_f32(&c->r);
	lf_bin_reader_u8(&c->r);  /* reset particle system */
	e->birth_rate = lf_bin_reader_f32(&c->r);
	e->lifetime = lf_bin_reader_f32(&c->r);
	e->lifetime_variation = lf_bin_reader_f32(&c->r);
	e->use_birth_rate = lf_bin_reader_u8(&c->r) != 0;
	e->spawn_on_death = lf_bin_reader_u8(&c->r) != 0;
	read_floats(c, e->emitter_dimensions, 3);
	e->emitter = read_ref(c);
	skip(c, 2 + 4 + 2 + 4 + 4);  /* spawn generations, percentage, multiplier, speed and direction chaos */
	n_particles = lf_bin_reader_u16(&c->r);
	e->max_particles = n_particles;
	lf_bin_reader_u16(&c->r);    /* valid */
	if (!need(c, n_particles, 40))
		return FALSE;
	skip(c, (gsize)n_particles * 40);
	read_ref(c);       /* emitter modifier */
	b->data = read_ref(c);  /* first particle modifier */
	e->modifier = b->data;
	read_ref(c);       /* collider */
	lf_bin_reader_u8(&c->r);  /* static target bound */
	return ok(c);
}

/* --- particle modifiers --- */

static void
particle_modifier(
	Ctx      *c,
	NifBlock *b
){
	b->next_extra = read_ref(c);  /* next modifier */
	b->target = read_ref(c);      /* controller */
}

static gboolean
gravity(
	Ctx      *c,
	NifBlock *b
){
	particle_modifier(c, b);
	b->modifier[0] = lf_bin_reader_f32(&c->r);           /* decay */
	b->modifier[1] = lf_bin_reader_f32(&c->r);           /* force */
	b->modifier[2] = (gfloat)lf_bin_reader_u32(&c->r);   /* 0 point, 1 planar */
	read_floats(c, b->modifier + 3, 6);                  /* position, direction */
	return ok(c);
}

static gboolean
grow_fade(
	Ctx      *c,
	NifBlock *b
){
	particle_modifier(c, b);
	b->modifier[0] = lf_bin_reader_f32(&c->r);  /* grow time */
	b->modifier[1] = lf_bin_reader_f32(&c->r);  /* fade time */
	return ok(c);
}

static gboolean
color_modifier(
	Ctx      *c,
	NifBlock *b
){
	particle_modifier(c, b);
	b->data = read_ref(c);
	return ok(c);
}

static gboolean
particle_rotation(
	Ctx      *c,
	NifBlock *b
){
	particle_modifier(c, b);
	lf_bin_reader_u8(&c->r);
	skip(c, 16);  /* initial axis, speed */
	return ok(c);
}

static gboolean
particle_bomb(
	Ctx      *c,
	NifBlock *b
){
	particle_modifier(c, b);
	skip(c, 16);              /* decay, duration, delta v, start */
	lf_bin_reader_u32(&c->r); /* decay type */
	skip(c, 24);              /* position, direction */
	return ok(c);
}

static gboolean
planar_collider(
	Ctx      *c,
	NifBlock *b
){
	particle_modifier(c, b);
	lf_bin_reader_f32(&c->r);  /* bounce */
	skip(c, 8 + 36 + 16);      /* height, width, position, x and y vectors, plane */
	return ok(c);
}

static gboolean
spherical_collider(
	Ctx      *c,
	NifBlock *b
){
	particle_modifier(c, b);
	lf_bin_reader_f32(&c->r);  /* bounce */
	skip(c, 16);               /* radius, position */
	return ok(c);
}

/* --- skinning --- */

static gboolean
skin_instance(
	Ctx      *c,
	NifBlock *b
){
	b->skin_data = read_ref(c);
	b->skeleton_root = read_ref(c);
	b->bones = read_refs(c);
	return ok(c);
}

static gboolean
skin_data(
	Ctx      *c,
	NifBlock *b
){
	NifSkinData *s;
	guint32 n_bones;
	guint i;

	s = g_new0(NifSkinData, 1);
	b->skin_info = s;
	read_floats(c, s->rotation, 9);
	read_floats(c, s->translation, 3);
	s->scale = lf_bin_reader_f32(&c->r);
	n_bones = lf_bin_reader_u32(&c->r);
	read_ref(c);  /* skin partition (none in Morrowind) */
	if (!need(c, n_bones, 70))
		return FALSE;
	s->bones = g_new0(NifBoneData, n_bones > 0 ? n_bones : 1);
	s->n_bones = n_bones;
	for (i = 0; i < n_bones && ok(c); i++) {
		NifBoneData *bone;
		guint16 n;
		guint k;

		bone = &s->bones[i];
		read_floats(c, bone->rotation, 9);
		read_floats(c, bone->translation, 3);
		bone->scale = lf_bin_reader_f32(&c->r);
		skip(c, 16);  /* bounding sphere */
		n = lf_bin_reader_u16(&c->r);
		if (!need(c, n, 6))
			return FALSE;
		bone->n_weights = n;
		bone->vertices = g_new(guint16, n > 0 ? n : 1);
		bone->weights = g_new(gfloat, n > 0 ? n : 1);
		for (k = 0; k < n; k++) {
			bone->vertices[k] = lf_bin_reader_u16(&c->r);
			bone->weights[k] = lf_bin_reader_f32(&c->r);
		}
	}
	return ok(c);
}

/* --- lights, cameras, effects --- */

static gboolean
dynamic_effect(
	Ctx      *c,
	NifBlock *b
){
	guint32 n;

	if (!av_object(c, b))
		return FALSE;
	n = lf_bin_reader_u32(&c->r);
	if (!need(c, n, 4))
		return FALSE;
	skip(c, (gsize)n * 4);  /* affected node pointers */
	return ok(c);
}

static gboolean
light(
	Ctx      *c,
	NifBlock *b
){
	if (!dynamic_effect(c, b))
		return FALSE;
	lf_bin_reader_f32(&c->r);       /* dimmer */
	read_floats(c, b->ambient, 3);
	read_floats(c, b->diffuse, 3);
	read_floats(c, b->specular, 3);
	return ok(c);
}

static gboolean
point_light(
	Ctx      *c,
	NifBlock *b
){
	if (!light(c, b))
		return FALSE;
	skip(c, 12);  /* constant, linear, quadratic attenuation */
	return ok(c);
}

static gboolean
spot_light(
	Ctx      *c,
	NifBlock *b
){
	if (!point_light(c, b))
		return FALSE;
	skip(c, 8);  /* cutoff angle, exponent */
	return ok(c);
}

static gboolean
texture_effect(
	Ctx      *c,
	NifBlock *b
){
	if (!dynamic_effect(c, b))
		return FALSE;
	skip(c, 36 + 12);         /* projection matrix, translation */
	skip(c, 16);              /* filtering, clamping, type, coordinate generation */
	b->data = read_ref(c);    /* source texture */
	lf_bin_reader_u8(&c->r);  /* enable plane */
	skip(c, 16 + 6);          /* plane, PS2 L, PS2 K, unknown */
	return ok(c);
}

static gboolean
camera(
	Ctx      *c,
	NifBlock *b
){
	if (!av_object(c, b))
		return FALSE;
	skip(c, 24 + 16 + 4);      /* frustum, viewport, LOD adjust */
	read_ref(c);               /* scene */
	lf_bin_reader_u32(&c->r);  /* screen polygons */
	return ok(c);
}

/* --- the type table --- */

typedef gboolean (*BlockReader)(Ctx *c, NifBlock *b);

typedef struct {
	const gchar *name;
	BlockReader  read;
	NifKind      kind;
} BlockType;

static const BlockType block_types[] = {
	{ "NiNode", node, NIF_KIND_NODE },
	{ "RootCollisionNode", node, NIF_KIND_NODE },
	{ "NiBSAnimationNode", node, NIF_KIND_NODE },
	{ "NiBSParticleNode", node, NIF_KIND_NODE },
	{ "NiBillboardNode", node, NIF_KIND_NODE },
	{ "AvoidNode", node, NIF_KIND_NODE },
	{ "NiCollisionSwitch", node, NIF_KIND_NODE },
	{ "NiSwitchNode", switch_node, NIF_KIND_NODE },
	{ "NiLODNode", lod_node, NIF_KIND_NODE },
	{ "NiSortAdjustNode", sort_adjust_node, NIF_KIND_NODE },
	{ "NiTriShape", geometry, NIF_KIND_TRI_SHAPE },
	{ "NiTriStrips", geometry, NIF_KIND_TRI_SHAPE },
	{ "NiParticles", geometry, NIF_KIND_PARTICLES },
	{ "NiAutoNormalParticles", geometry, NIF_KIND_PARTICLES },
	{ "NiRotatingParticles", geometry, NIF_KIND_PARTICLES },
	{ "NiLines", geometry, NIF_KIND_LINES },
	{ "NiTriShapeData", tri_shape_data, NIF_KIND_GEOMETRY_DATA },
	{ "NiTriStripsData", tri_strips_data, NIF_KIND_GEOMETRY_DATA },
	{ "NiParticlesData", particles_data, NIF_KIND_GEOMETRY_DATA },
	{ "NiAutoNormalParticlesData", particles_data, NIF_KIND_GEOMETRY_DATA },
	{ "NiRotatingParticlesData", rotating_particles_data, NIF_KIND_GEOMETRY_DATA },
	{ "NiLinesData", lines_data, NIF_KIND_GEOMETRY_DATA },
	{ "NiTexturingProperty", texturing_property, NIF_KIND_TEXTURING },
	{ "NiMaterialProperty", material_property, NIF_KIND_MATERIAL },
	{ "NiAlphaProperty", alpha_property, NIF_KIND_ALPHA },
	{ "NiVertexColorProperty", vertex_color_property, NIF_KIND_VERTEX_COLOR },
	{ "NiZBufferProperty", flags_property, NIF_KIND_ZBUFFER },
	{ "NiWireframeProperty", flags_property, NIF_KIND_WIREFRAME },
	{ "NiSpecularProperty", flags_property, NIF_KIND_PROPERTY },
	{ "NiDitherProperty", flags_property, NIF_KIND_PROPERTY },
	{ "NiShadeProperty", flags_property, NIF_KIND_PROPERTY },
	{ "NiStencilProperty", stencil_property, NIF_KIND_STENCIL },
	{ "NiFogProperty", fog_property, NIF_KIND_PROPERTY },
	{ "NiSourceTexture", source_texture, NIF_KIND_SOURCE_TEXTURE },
	{ "NiPixelData", pixel_data, NIF_KIND_DATA },
	{ "NiPalette", palette, NIF_KIND_DATA },
	{ "NiStringExtraData", string_extra, NIF_KIND_STRING_EXTRA },
	{ "NiTextKeyExtraData", text_key_extra, NIF_KIND_TEXT_KEYS },
	{ "NiVertWeightsExtraData", vert_weights_extra, NIF_KIND_EXTRA },
	{ "NiSequenceStreamHelper", sequence_helper, NIF_KIND_SEQUENCE_HELPER },
	{ "NiKeyframeController", data_controller, NIF_KIND_CONTROLLER },
	{ "NiVisController", data_controller, NIF_KIND_CONTROLLER },
	{ "NiAlphaController", data_controller, NIF_KIND_CONTROLLER },
	{ "NiMaterialColorController", data_controller, NIF_KIND_CONTROLLER },
	{ "NiRollController", data_controller, NIF_KIND_CONTROLLER },
	{ "NiLightColorController", data_controller, NIF_KIND_CONTROLLER },
	{ "NiUVController", uv_controller, NIF_KIND_CONTROLLER },
	{ "NiPathController", path_controller, NIF_KIND_CONTROLLER },
	{ "NiGeomMorpherController", geom_morpher_controller, NIF_KIND_CONTROLLER },
	{ "NiLookAtController", look_at_controller, NIF_KIND_CONTROLLER },
	{ "NiFlipController", flip_controller, NIF_KIND_CONTROLLER },
	{ "NiParticleSystemController", particle_system_controller, NIF_KIND_CONTROLLER },
	{ "NiBSPArrayController", particle_system_controller, NIF_KIND_CONTROLLER },
	{ "NiKeyframeData", keyframe_data, NIF_KIND_KEYFRAME_DATA },
	{ "NiVisData", vis_data, NIF_KIND_DATA },
	{ "NiFloatData", float_data, NIF_KIND_DATA },
	{ "NiPosData", pos_data, NIF_KIND_DATA },
	{ "NiColorData", color_data, NIF_KIND_DATA },
	{ "NiUVData", uv_data, NIF_KIND_DATA },
	{ "NiMorphData", morph_data, NIF_KIND_DATA },
	{ "NiGravity", gravity, NIF_KIND_DATA },
	{ "NiParticleGrowFade", grow_fade, NIF_KIND_DATA },
	{ "NiParticleColorModifier", color_modifier, NIF_KIND_DATA },
	{ "NiParticleRotation", particle_rotation, NIF_KIND_DATA },
	{ "NiParticleBomb", particle_bomb, NIF_KIND_DATA },
	{ "NiPlanarCollider", planar_collider, NIF_KIND_DATA },
	{ "NiSphericalCollider", spherical_collider, NIF_KIND_DATA },
	{ "NiSkinInstance", skin_instance, NIF_KIND_SKIN_INSTANCE },
	{ "NiSkinData", skin_data, NIF_KIND_SKIN_DATA },
	{ "NiAmbientLight", light, NIF_KIND_DYNAMIC_EFFECT },
	{ "NiDirectionalLight", light, NIF_KIND_DYNAMIC_EFFECT },
	{ "NiPointLight", point_light, NIF_KIND_DYNAMIC_EFFECT },
	{ "NiSpotLight", spot_light, NIF_KIND_DYNAMIC_EFFECT },
	{ "NiTextureEffect", texture_effect, NIF_KIND_DYNAMIC_EFFECT },
	{ "NiCamera", camera, NIF_KIND_CAMERA },
	{ NULL, NULL, NIF_KIND_OTHER }
};

static const BlockType *
find_block_type(const gchar *name)
{
	guint i;

	for (i = 0; block_types[i].name != NULL; i++) {
		if (strcmp(block_types[i].name, name) == 0)
			return &block_types[i];
	}
	return NULL;
}

/* --- reference validation --- */

static gboolean
ref_ok(
	LfMwNif *self,
	gint32   ref
){
	return ref == -1 || (ref >= 0 && (guint32)ref < self->n_blocks);
}

static gboolean
refs_ok(
	LfMwNif *self,
	GArray  *refs
){
	guint i;

	if (refs == NULL)
		return TRUE;
	for (i = 0; i < refs->len; i++) {
		if (!ref_ok(self, g_array_index(refs, gint32, i)))
			return FALSE;
	}
	return TRUE;
}

/*
 * check_refs:
 * Every reference of every block must be -1 or a block index; children
 * and properties must also name blocks of a sensible kind so builders
 * never read a texture as a node.
 */
static gboolean
check_refs(
	LfMwNif  *self,
	GError  **error
){
	guint i;
	guint s;

	for (i = 0; i < self->n_blocks; i++) {
		NifBlock *b;
		gboolean good;

		b = &self->blocks[i];
		good = ref_ok(self, b->extra_data) && ref_ok(self, b->controller) &&
		       refs_ok(self, b->properties) && refs_ok(self, b->children) &&
		       refs_ok(self, b->effects) && ref_ok(self, b->data) &&
		       ref_ok(self, b->skin) && ref_ok(self, b->pixel_data) &&
		       ref_ok(self, b->skin_data) && ref_ok(self, b->skeleton_root) &&
		       refs_ok(self, b->bones) && ref_ok(self, b->next_controller) &&
		       ref_ok(self, b->target) && ref_ok(self, b->next_extra);
		for (s = 0; s < NIF_TEX_SLOTS; s++)
			good = good && ref_ok(self, b->textures[s].source);
		good = good && (b->emitter == NULL || ref_ok(self, b->emitter->emitter));
		if (!good) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: block %u (%s) references a block that does not exist",
			            self->label, i, b->type_name);
			return FALSE;
		}

		/* geometry must point at geometry data, skins at skin data */
		if ((b->kind == NIF_KIND_TRI_SHAPE || b->kind == NIF_KIND_PARTICLES ||
		     b->kind == NIF_KIND_LINES) && b->data >= 0 &&
		    self->blocks[b->data].kind != NIF_KIND_GEOMETRY_DATA) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: geometry block %u uses %s as its data", self->label, i,
			            self->blocks[b->data].type_name);
			return FALSE;
		}
		if (b->kind == NIF_KIND_TRI_SHAPE && b->skin >= 0 &&
		    self->blocks[b->skin].kind != NIF_KIND_SKIN_INSTANCE) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: geometry block %u uses %s as its skin", self->label, i,
			            self->blocks[b->skin].type_name);
			return FALSE;
		}
		if (b->kind == NIF_KIND_SKIN_INSTANCE && b->skin_data >= 0 &&
		    self->blocks[b->skin_data].kind != NIF_KIND_SKIN_DATA) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: skin instance %u uses %s as its data", self->label, i,
			            self->blocks[b->skin_data].type_name);
			return FALSE;
		}
	}
	return TRUE;
}

/* --- parsing --- */

static void
block_defaults(NifBlock *b)
{
	guint s;

	b->extra_data = -1;
	b->controller = -1;
	b->data = -1;
	b->skin = -1;
	b->pixel_data = -1;
	b->px_palette = -1;
	b->skin_data = -1;
	b->skeleton_root = -1;
	b->next_controller = -1;
	b->target = -1;
	b->next_extra = -1;
	b->scale = 1.0f;
	b->alpha = 1.0f;
	for (s = 0; s < NIF_TEX_SLOTS; s++)
		b->textures[s].source = -1;
}

static gboolean
parse(
	LfMwNif       *self,
	const guint8  *data,
	gsize          length,
	GError       **error
){
	Ctx c;
	const guint8 *newline;
	gsize line_len;
	guint32 version;
	guint32 n_blocks;
	guint32 n_roots;
	guint32 i;

	memset(&c, 0, sizeof c);
	c.label = self->label;
	c.error = error;
	c.type = "header";

	/* "NetImmerse File Format, Version 4.0.0.2" and a newline */
	newline = memchr(data, '\n', MIN(length, (gsize)NIF_MAX_HEADER_LINE));
	if (newline == NULL || length < strlen(NIF_HEADER_PREFIX) ||
	    memcmp(data, NIF_HEADER_PREFIX, strlen(NIF_HEADER_PREFIX)) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: not a NetImmerse file (no header line)", self->label);
		return FALSE;
	}
	line_len = (gsize)(newline - data) + 1;
	lf_bin_reader_init(&c.r, data, length);
	lf_bin_reader_skip(&c.r, line_len);

	version = lf_bin_reader_u32(&c.r);
	n_blocks = lf_bin_reader_u32(&c.r);
	if (!lf_bin_reader_check(&c.r, self->label, error))
		return FALSE;
	if (version != LF_MW_NIF_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: NIF version 0x%08x is not Morrowind's 4.0.0.2", self->label, version);
		return FALSE;
	}
	/* every block needs at least a 4-byte type name length */
	if (n_blocks > LF_MW_NIF_MAX_BLOCKS ||
	    (guint64)n_blocks * 4 > (guint64)lf_bin_reader_remaining(&c.r)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: %u blocks cannot fit the file", self->label, n_blocks);
		return FALSE;
	}

	self->blocks = g_new0(NifBlock, n_blocks > 0 ? n_blocks : 1);
	self->n_blocks = n_blocks;
	for (i = 0; i < n_blocks; i++)
		block_defaults(&self->blocks[i]);

	for (i = 0; i < n_blocks; i++) {
		NifBlock *b;
		const BlockType *type;

		b = &self->blocks[i];
		c.block = i;
		c.type = NULL;
		b->type_name = read_string(&c);
		if (b->type_name == NULL || !ok(&c)) {
			if (!c.failed)
				fail(&c, "file ends before the block's type name");
			return FALSE;
		}
		c.type = b->type_name;
		type = find_block_type(b->type_name);
		if (type == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
			            "%s: block %u has unsupported type \"%s\"", self->label, i,
			            b->type_name);
			return FALSE;
		}
		b->kind = type->kind;
		if (!type->read(&c, b) || !ok(&c)) {
			if (!c.failed)
				fail(&c, "file ends inside the block");
			return FALSE;
		}
	}

	/* footer: the roots */
	c.block = n_blocks;
	c.type = "footer";
	n_roots = lf_bin_reader_u32(&c.r);
	if (!need(&c, n_roots, 4)) {
		if (!c.failed)
			fail(&c, "file ends before the root list");
		return FALSE;
	}
	for (i = 0; i < n_roots; i++) {
		gint32 root;

		root = read_ref(&c);
		if (root < 0 || (guint32)root >= n_blocks) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: root %u names block %d of %u", self->label, i, root, n_blocks);
			return FALSE;
		}
		g_array_append_val(self->roots, root);
	}
	if (!ok(&c)) {
		fail(&c, "file ends inside the root list");
		return FALSE;
	}
	return check_refs(self, error);
}

LfMwNif *
lf_mw_nif_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	GError      **error
){
	g_autoptr(LfMwNif) self = NULL;
	const guint8 *data;
	gsize length;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfMwNif *)g_object_new(LF_TYPE_MW_NIF, NULL);
	self->label = g_strdup(name != NULL ? name : "NIF");
	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	if (data == NULL)
		data = (const guint8 *)"";
	if (!parse(self, data, length, error))
		return NULL;
	return g_steal_pointer(&self);
}

LfMwNif *
lf_mw_nif_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GMappedFile) mapped = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autofree gchar *base = NULL;

	g_return_val_if_fail(path != NULL, NULL);

	mapped = g_mapped_file_new(path, FALSE, error);
	if (mapped == NULL)
		return NULL;
	bytes = g_mapped_file_get_bytes(mapped);
	base = g_path_get_basename(path);
	return lf_mw_nif_new_from_bytes(bytes, base, error);
}

/* --- accessors --- */

const NifBlock *
lf_mw_nif_peek_block(
	LfMwNif *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_MW_NIF(self), NULL);
	g_return_val_if_fail(index < self->n_blocks, NULL);
	return &self->blocks[index];
}

const gchar *
lf_mw_nif_get_name(LfMwNif *self)
{
	g_return_val_if_fail(LF_IS_MW_NIF(self), NULL);
	return self->label;
}

guint
lf_mw_nif_get_block_count(LfMwNif *self)
{
	g_return_val_if_fail(LF_IS_MW_NIF(self), 0);
	return self->n_blocks;
}

const gchar *
lf_mw_nif_get_block_type_name(
	LfMwNif *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_MW_NIF(self), NULL);

	if (index >= self->n_blocks)
		return NULL;
	return self->blocks[index].type_name;
}

const gchar *
lf_mw_nif_get_block_name(
	LfMwNif *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_MW_NIF(self), NULL);

	if (index >= self->n_blocks)
		return NULL;
	return self->blocks[index].name;
}

guint
lf_mw_nif_get_root_count(LfMwNif *self)
{
	g_return_val_if_fail(LF_IS_MW_NIF(self), 0);
	return self->roots->len;
}

gint
lf_mw_nif_get_root(
	LfMwNif *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_MW_NIF(self), -1);

	if (index >= self->roots->len)
		return -1;
	return g_array_index(self->roots, gint32, index);
}

const gint32 *
lf_mw_nif_get_children(
	LfMwNif *self,
	guint    index,
	guint   *out_count
){
	const NifBlock *b;

	g_return_val_if_fail(LF_IS_MW_NIF(self), NULL);
	g_return_val_if_fail(out_count != NULL, NULL);

	*out_count = 0;
	if (index >= self->n_blocks)
		return NULL;
	b = &self->blocks[index];
	if (b->children == NULL)
		return NULL;
	*out_count = b->children->len;
	return (const gint32 *)b->children->data;
}

guint
lf_mw_nif_count_type(
	LfMwNif     *self,
	const gchar *type_name
){
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_MW_NIF(self), 0);
	g_return_val_if_fail(type_name != NULL, 0);

	count = 0;
	for (i = 0; i < self->n_blocks; i++) {
		if (g_strcmp0(self->blocks[i].type_name, type_name) == 0)
			count++;
	}
	return count;
}

GStrv
lf_mw_nif_get_texture_names(LfMwNif *self)
{
	g_autoptr(GStrvBuilder) builder = NULL;
	g_autoptr(GHashTable) seen = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_MW_NIF(self), NULL);

	builder = g_strv_builder_new();
	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (i = 0; i < self->n_blocks; i++) {
		const NifBlock *b;
		g_autofree gchar *lower = NULL;

		b = &self->blocks[i];
		if (b->kind != NIF_KIND_SOURCE_TEXTURE || !b->external || b->file_name == NULL ||
		    b->file_name[0] == '\0')
			continue;
		lower = g_ascii_strdown(b->file_name, -1);
		if (g_hash_table_contains(seen, lower))
			continue;
		g_hash_table_add(seen, g_steal_pointer(&lower));
		g_strv_builder_add(builder, b->file_name);
	}
	return g_strv_builder_end(builder);
}

/* --- dump --- */

static void
dump_block(
	LfMwNif   *self,
	GString   *out,
	gint32     index,
	guint      depth,
	gboolean  *visited
){
	const NifBlock *b;
	guint i;

	if (index < 0)
		return;
	b = &self->blocks[index];
	for (i = 0; i < depth; i++)
		g_string_append(out, "  ");
	g_string_append_printf(out, "[%d] %s", index, b->type_name);
	if (b->name != NULL && b->name[0] != '\0')
		g_string_append_printf(out, " \"%s\"", b->name);
	if (visited[index]) {
		g_string_append(out, " (shared, see above)\n");
		return;
	}
	visited[index] = TRUE;

	if (b->kind == NIF_KIND_NODE || b->kind == NIF_KIND_TRI_SHAPE ||
	    b->kind == NIF_KIND_PARTICLES || b->kind == NIF_KIND_LINES ||
	    b->kind == NIF_KIND_DYNAMIC_EFFECT || b->kind == NIF_KIND_CAMERA) {
		g_string_append_printf(out, " at (%.2f %.2f %.2f)", (gdouble)b->translation[0],
		                       (gdouble)b->translation[1], (gdouble)b->translation[2]);
		if (b->scale != 1.0f)
			g_string_append_printf(out, " scale %.3f", (gdouble)b->scale);
		if ((b->flags & 1) != 0)
			g_string_append(out, " hidden");
	}
	if (b->data >= 0 && self->blocks[b->data].geom != NULL) {
		const NifGeomData *g = self->blocks[b->data].geom;

		g_string_append_printf(out, ": %u vertices, %u triangles, %u UV sets%s%s",
		                       g->n_vertices, g->n_triangles, g->n_uv_sets,
		                       g->normals != NULL ? ", normals" : "",
		                       g->colors != NULL ? ", colours" : "");
	}
	if (b->skin >= 0) {
		const NifBlock *skin = &self->blocks[b->skin];

		g_string_append_printf(out, ", skinned to %u bones", skin->bones != NULL ? skin->bones->len : 0);
	}
	if (b->kind == NIF_KIND_SOURCE_TEXTURE)
		g_string_append_printf(out, ": %s", b->external ? (b->file_name != NULL ? b->file_name : "") : "(internal)");
	if (b->kind == NIF_KIND_ALPHA)
		g_string_append_printf(out, ": flags 0x%04x threshold %u", b->flags, b->threshold);
	if (b->kind == NIF_KIND_MATERIAL)
		g_string_append_printf(out, ": diffuse (%.2f %.2f %.2f) alpha %.2f",
		                       (gdouble)b->diffuse[0], (gdouble)b->diffuse[1],
		                       (gdouble)b->diffuse[2], (gdouble)b->alpha);
	if (b->kind == NIF_KIND_STRING_EXTRA && b->string_value != NULL)
		g_string_append_printf(out, ": \"%s\"", b->string_value);
	if (b->kind == NIF_KIND_TEXT_KEYS && b->text_keys != NULL)
		g_string_append_printf(out, ": %u text keys", b->text_keys->len);
	if (b->kind == NIF_KIND_CONTROLLER)
		g_string_append_printf(out, ": %.3f .. %.3f s", (gdouble)b->start_time,
		                       (gdouble)b->stop_time);
	if (b->kind == NIF_KIND_KEYFRAME_DATA && b->keyframe != NULL) {
		const NifKeyframe *k = b->keyframe;
		guint rot = k->rotations != NULL ? k->rotations->len : 0;

		if (k->rotation_type == LF_MW_KEY_TYPE_XYZ_ROTATION)
			rot = (k->xyz[0].keys != NULL ? k->xyz[0].keys->len : 0);
		g_string_append_printf(out, ": %u rotation, %u translation, %u scale keys", rot,
		                       k->translations.keys != NULL ? k->translations.keys->len : 0,
		                       k->scales.keys != NULL ? k->scales.keys->len : 0);
	}
	g_string_append_c(out, '\n');

	if (depth > 64)
		return;
	if (b->properties != NULL) {
		for (i = 0; i < b->properties->len; i++)
			dump_block(self, out, g_array_index(b->properties, gint32, i), depth + 1, visited);
	}
	if (b->kind == NIF_KIND_TEXTURING) {
		for (i = 0; i < NIF_TEX_SLOTS; i++) {
			if (b->textures[i].present)
				dump_block(self, out, b->textures[i].source, depth + 1, visited);
		}
	}
	dump_block(self, out, b->extra_data, depth + 1, visited);
	dump_block(self, out, b->next_extra, depth, visited);
	dump_block(self, out, b->controller, depth + 1, visited);
	if (b->kind == NIF_KIND_CONTROLLER) {
		dump_block(self, out, b->data, depth + 1, visited);
		dump_block(self, out, b->next_controller, depth, visited);
	}
	if (b->kind != NIF_KIND_CONTROLLER)
		dump_block(self, out, b->data, depth + 1, visited);
	dump_block(self, out, b->skin, depth + 1, visited);
	dump_block(self, out, b->skin_data, depth + 1, visited);
	if (b->children != NULL) {
		for (i = 0; i < b->children->len; i++)
			dump_block(self, out, g_array_index(b->children, gint32, i), depth + 1, visited);
	}
	if (b->effects != NULL) {
		for (i = 0; i < b->effects->len; i++)
			dump_block(self, out, g_array_index(b->effects, gint32, i), depth + 1, visited);
	}
}

gchar *
lf_mw_nif_dump(LfMwNif *self)
{
	GString *out;
	g_autofree gboolean *visited = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_MW_NIF(self), NULL);

	out = g_string_new(NULL);
	g_string_append_printf(out, "%s: NIF 4.0.0.2, %u blocks, %u roots\n", self->label,
	                       self->n_blocks, self->roots->len);
	visited = g_new0(gboolean, self->n_blocks > 0 ? self->n_blocks : 1);
	for (i = 0; i < self->roots->len; i++)
		dump_block(self, out, g_array_index(self->roots, gint32, i), 0, visited);

	for (i = 0; i < self->n_blocks; i++) {
		if (visited[i])
			continue;
		g_string_append(out, "unreached: ");
		dump_block(self, out, (gint32)i, 0, visited);
	}
	return g_string_free(out, FALSE);
}
