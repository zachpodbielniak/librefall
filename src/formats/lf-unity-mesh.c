/*
 * lf-unity-mesh.c - Unity Mesh objects (the geometry of mod prefabs)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Written from the public descriptions of Unity's serialized Mesh (the
 * layout every open Unity asset tool documents).  What is read:
 *
 *   m_VertexData: m_VertexCount, m_Channels (stream, offset, format,
 *     dimension per channel) and the vertex bytes (m_DataSize, or the
 *     m_StreamData range of the bundle's .resS node).  The channels are
 *     grouped into streams; a stream's stride is the sum of its channels'
 *     sizes, the streams follow each other, each starting on a 16-byte
 *     boundary.  Unity 2018 and later list 14 channels (vertex, normal,
 *     tangent, colour, eight UV sets, blend weights and indices), Unity 5
 *     and 2017 eight (vertex, normal, colour, four UV sets, tangent).
 *   formats: Unity 2019 and later use VertexFormat (float, half, unorm8,
 *     snorm8, unorm16, snorm16, uint8, sint8, uint16, sint16, uint32,
 *     sint32); earlier versions VertexChannelFormat (float, half, colour,
 *     byte, uint32), mapped onto the former.
 *   m_IndexFormat (0: 16-bit, 1: 32-bit) and m_IndexBuffer;
 *   m_SubMeshes: firstByte, indexCount, topology, baseVertex.
 *
 * Positions, normals, the first UV set and vertex colours are decoded;
 * tangents, other UV sets and skinning are not drawn by librefall.
 * Compressed meshes (m_MeshCompression, m_CompressedMesh) fail with
 * LF_ERROR_UNSUPPORTED: none of the Daggerfall Unity mods we know of
 * ship one (Unity's mod builder leaves meshes uncompressed).
 */

#include "librefall.h"
#include "formats/lf-unity-private.h"

#include <math.h>
#include <string.h>

/* the channel slots librefall reads, by layout */
#define CHANNEL_VERTEX   (0)
#define CHANNEL_NORMAL   (1)

/* VertexFormat (Unity 2019+) */
#define FORMAT_FLOAT   (0)
#define FORMAT_HALF    (1)
#define FORMAT_UNORM8  (2)
#define FORMAT_SNORM8  (3)
#define FORMAT_UNORM16 (4)
#define FORMAT_SNORM16 (5)
#define FORMAT_UINT8   (6)
#define FORMAT_SINT8   (7)
#define FORMAT_UINT16  (8)
#define FORMAT_SINT16  (9)
#define FORMAT_UINT32  (10)
#define FORMAT_SINT32  (11)

/* a mesh bigger than this is refused (real Daggerfall props stay far below) */
#define MAX_VERTICES (4u * 1024u * 1024u)

/* ------------------------------------------------------------------ */
/* reference counting                                                 */
/* ------------------------------------------------------------------ */

LfUnityMesh *
lf_unity_mesh_ref(LfUnityMesh *mesh)
{
	g_return_val_if_fail(mesh != NULL, NULL);
	g_atomic_int_inc(&mesh->ref_count);
	return mesh;
}

void
lf_unity_mesh_unref(LfUnityMesh *mesh)
{
	guint i;

	if (mesh == NULL || !g_atomic_int_dec_and_test(&mesh->ref_count))
		return;
	for (i = 0; i < mesh->n_submeshes; i++)
		g_free(mesh->submeshes[i].indices);
	g_free(mesh->submeshes);
	g_free(mesh->positions);
	g_free(mesh->normals);
	g_free(mesh->uvs);
	g_free(mesh->colors);
	g_free(mesh->name);
	g_free(mesh);
}

/* ------------------------------------------------------------------ */
/* scalar conversions                                                 */
/* ------------------------------------------------------------------ */

gfloat
lf_unity_half_to_float(guint16 bits)
{
	guint32 sign;
	guint32 exponent;
	guint32 mantissa;
	guint32 out;
	gfloat f;

	sign = (guint32)(bits & 0x8000u) << 16;
	exponent = (bits >> 10) & 0x1fu;
	mantissa = bits & 0x3ffu;
	if (exponent == 0) {
		/* zero or subnormal: m * 2^-24 */
		f = (gfloat)mantissa / 16777216.0f;
		return sign != 0 ? -f : f;
	}
	if (exponent == 31)
		out = sign | 0x7f800000u | (mantissa << 13);   /* inf / nan */
	else
		out = sign | ((exponent + 112u) << 23) | (mantissa << 13);
	memcpy(&f, &out, sizeof(f));
	return f;
}

/* the byte size of one component of VertexFormat @format, 0 if unknown */
static guint
format_size(gint format)
{
	switch (format) {
	case FORMAT_FLOAT:
	case FORMAT_UINT32:
	case FORMAT_SINT32:
		return 4;
	case FORMAT_HALF:
	case FORMAT_UNORM16:
	case FORMAT_SNORM16:
	case FORMAT_UINT16:
	case FORMAT_SINT16:
		return 2;
	case FORMAT_UNORM8:
	case FORMAT_SNORM8:
	case FORMAT_UINT8:
	case FORMAT_SINT8:
		return 1;
	default:
		return 0;
	}
}

/* VertexChannelFormat (before 2019) -> VertexFormat */
static gint
format_from_old(gint format)
{
	switch (format) {
	case 0:  return FORMAT_FLOAT;
	case 1:  return FORMAT_HALF;
	case 2:  return FORMAT_UNORM8;   /* kChannelFormatColor */
	case 3:  return FORMAT_UINT8;    /* kChannelFormatByte */
	case 4:  return FORMAT_UINT32;
	default: return -1;
	}
}

/* one little-endian component at @p as a float (normalized formats to -1 .. 1 / 0 .. 1) */
static gfloat
read_component(
	const guint8 *p,
	gint          format
){
	guint32 u32;
	guint16 u16;
	gfloat f;

	switch (format) {
	case FORMAT_FLOAT:
		u32 = (guint32)p[0] | ((guint32)p[1] << 8) | ((guint32)p[2] << 16) | ((guint32)p[3] << 24);
		memcpy(&f, &u32, sizeof(f));
		return f;
	case FORMAT_HALF:
		u16 = (guint16)(p[0] | (p[1] << 8));
		return lf_unity_half_to_float(u16);
	case FORMAT_UNORM8:
		return (gfloat)p[0] / 255.0f;
	case FORMAT_SNORM8:
		return MAX((gfloat)(gint8)p[0] / 127.0f, -1.0f);
	case FORMAT_UNORM16:
		return (gfloat)(guint16)(p[0] | (p[1] << 8)) / 65535.0f;
	case FORMAT_SNORM16:
		return MAX((gfloat)(gint16)(guint16)(p[0] | (p[1] << 8)) / 32767.0f, -1.0f);
	case FORMAT_UINT8:
		return (gfloat)p[0];
	case FORMAT_SINT8:
		return (gfloat)(gint8)p[0];
	case FORMAT_UINT16:
		return (gfloat)(guint16)(p[0] | (p[1] << 8));
	case FORMAT_SINT16:
		return (gfloat)(gint16)(guint16)(p[0] | (p[1] << 8));
	case FORMAT_UINT32:
		return (gfloat)((guint32)p[0] | ((guint32)p[1] << 8) | ((guint32)p[2] << 16) |
		                ((guint32)p[3] << 24));
	case FORMAT_SINT32:
		return (gfloat)(gint32)((guint32)p[0] | ((guint32)p[1] << 8) | ((guint32)p[2] << 16) |
		                        ((guint32)p[3] << 24));
	default:
		return 0.0f;
	}
}

/* ------------------------------------------------------------------ */
/* vertex channels                                                    */
/* ------------------------------------------------------------------ */

typedef struct {
	gint  stream;
	guint offset;
	gint  format;     /* VertexFormat, -1 unknown */
	guint dimension;  /* 0: the channel is absent */
} Channel;

/* "2019.4.40f1" -> 2019; 0 when unreadable */
static guint
unity_major(const gchar *version)
{
	if (version == NULL || !g_ascii_isdigit(version[0]))
		return 0;
	return (guint)g_ascii_strtoull(version, NULL, 10);
}

/*
 * decode_channel:
 * Copies @want components of channel @c for every vertex into @out
 * (n_vertices * @want floats); missing components stay zero.
 */
static gboolean
decode_channel(
	const Channel  *c,
	const guint8   *data,
	gsize           length,
	const gsize    *stream_offsets,
	const guint    *stream_strides,
	guint           n_streams,
	guint           n_vertices,
	guint           want,
	gfloat         *out,
	const gchar    *what,
	GError        **error
){
	guint size;
	guint count;
	gsize base;
	guint stride;
	guint v;
	guint k;

	size = format_size(c->format);
	if (size == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "mesh %s channel: vertex format %d is not supported", what, c->format);
		return FALSE;
	}
	if (c->stream < 0 || (guint)c->stream >= n_streams) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "mesh %s channel names stream %d of %u", what, c->stream, n_streams);
		return FALSE;
	}
	base = stream_offsets[c->stream] + c->offset;
	stride = stream_strides[c->stream];
	count = MIN(c->dimension, want);
	/* the last vertex's channel must end inside the buffer */
	if (n_vertices > 0 &&
	    (c->offset + (gsize)c->dimension * size > stride ||
	     base + (gsize)(n_vertices - 1) * stride + (gsize)c->dimension * size > length)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "mesh %s channel runs past the vertex data (%" G_GSIZE_FORMAT " bytes)",
		            what, length);
		return FALSE;
	}
	for (v = 0; v < n_vertices; v++) {
		const guint8 *p;

		p = data + base + (gsize)v * stride;
		for (k = 0; k < count; k++)
			out[(gsize)v * want + k] = read_component(p + (gsize)k * size, c->format);
	}
	return TRUE;
}

/* reads m_Channels into @channels (up to 14); returns how many the mesh lists */
static guint
read_channels(
	LfUnityValue *value,
	guint         major,
	Channel      *channels
){
	LfUnityValue *list;
	guint n;
	guint i;

	list = lf_unity_value_get(value, "m_VertexData/m_Channels");
	if (list == NULL || list->kind != LF_UNITY_VALUE_ARRAY)
		return 0;
	n = MIN(list->children->len, 14u);
	for (i = 0; i < n; i++) {
		LfUnityValue *c;
		gint format;

		c = (LfUnityValue *)g_ptr_array_index(list->children, i);
		channels[i].stream = (gint)lf_unity_value_get_int(c, "stream", 0);
		channels[i].offset = (guint)lf_unity_value_get_int(c, "offset", 0);
		format = (gint)lf_unity_value_get_int(c, "format", 0);
		channels[i].format = major >= 2019 ? format : format_from_old(format);
		/* Unity 2019 keeps flags in the dimension's high bits */
		channels[i].dimension = (guint)lf_unity_value_get_int(c, "dimension", 0) & 0x0fu;
	}
	return list->children->len;
}

/* ------------------------------------------------------------------ */
/* submeshes                                                          */
/* ------------------------------------------------------------------ */

/* the index at @i of a 16- or 32-bit little-endian buffer */
static guint32
index_at(
	const guint8 *buffer,
	gboolean      wide,
	gsize         i
){
	if (wide)
		return (guint32)buffer[i * 4] | ((guint32)buffer[i * 4 + 1] << 8) |
		       ((guint32)buffer[i * 4 + 2] << 16) | ((guint32)buffer[i * 4 + 3] << 24);
	return (guint32)buffer[i * 2] | ((guint32)buffer[i * 2 + 1] << 8);
}

/*
 * read_submesh:
 * One m_SubMeshes entry into @out: triangles as they are, quads split
 * into two triangles (0 1 2, 0 2 3), other topologies (lines, points)
 * left empty.  Every index (with baseVertex) must name a vertex.
 */
static gboolean
read_submesh(
	LfUnityValue   *entry,
	guint           index,
	const guint8   *buffer,
	gsize           buffer_size,
	gboolean        wide,
	guint           n_vertices,
	LfUnitySubmesh *out,
	GError        **error
){
	gint64 first_byte;
	gint64 count;
	gint64 base_vertex;
	gsize width;
	gsize first;
	gsize k;
	guint n;

	first_byte = lf_unity_value_get_int(entry, "firstByte", -1);
	count = lf_unity_value_get_int(entry, "indexCount", -1);
	base_vertex = lf_unity_value_get_int(entry, "baseVertex", 0);
	out->topology = (gint)lf_unity_value_get_int(entry, "topology", 0);
	width = wide ? 4 : 2;
	if (first_byte < 0 || count < 0 || first_byte % (gint64)width != 0 ||
	    (guint64)first_byte > buffer_size ||
	    (guint64)count > (buffer_size - (gsize)first_byte) / width) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "submesh %u: %" G_GINT64_FORMAT " indices from byte %" G_GINT64_FORMAT
		            " do not fit the %" G_GSIZE_FORMAT "-byte index buffer",
		            index, count, first_byte, buffer_size);
		return FALSE;
	}
	if (out->topology != 0 && out->topology != 2) {
		g_debug("unity mesh: submesh %u has topology %d (lines or points); not drawn",
		        index, out->topology);
		return TRUE;
	}
	first = (gsize)first_byte / width;

	/* --- check every index before building anything --- */
	for (k = 0; k < (gsize)count; k++) {
		guint64 at;

		at = (guint64)index_at(buffer, wide, first + k) + (guint64)base_vertex;
		if (at >= n_vertices) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "submesh %u: index %" G_GUINT64_FORMAT " past the %u vertices",
			            index, at, n_vertices);
			return FALSE;
		}
	}

	/* --- triangles, or quads split into two --- */
	if (out->topology == 0) {
		n = (guint)((gsize)count / 3 * 3);
		out->indices = g_new(guint32, MAX(n, 1u));
		for (k = 0; k < n; k++)
			out->indices[k] = index_at(buffer, wide, first + k) + (guint32)base_vertex;
	} else {
		guint q;

		n = (guint)((gsize)count / 4 * 6);
		out->indices = g_new(guint32, MAX(n, 1u));
		for (q = 0; q < (guint)((gsize)count / 4); q++) {
			guint32 c[4];
			guint j;

			for (j = 0; j < 4; j++)
				c[j] = index_at(buffer, wide, first + (gsize)q * 4 + j) + (guint32)base_vertex;
			out->indices[q * 6 + 0] = c[0];
			out->indices[q * 6 + 1] = c[1];
			out->indices[q * 6 + 2] = c[2];
			out->indices[q * 6 + 3] = c[0];
			out->indices[q * 6 + 4] = c[2];
			out->indices[q * 6 + 5] = c[3];
		}
	}
	out->n_indices = n;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* the mesh                                                           */
/* ------------------------------------------------------------------ */

LfUnityMesh *
lf_unity_mesh_decode(
	LfUnityValue  *value,
	const gchar   *unity_version,
	GBytes        *stream,
	GError       **error
){
	g_autoptr(LfUnityMesh) mesh = NULL;
	Channel channels[14];
	gsize stream_offsets[8];
	guint stream_strides[8];
	LfUnityValue *subs;
	GBytes *vertex_bytes;
	GBytes *index_bytes;
	const guint8 *data;
	const guint8 *indices;
	gsize length;
	gsize index_size;
	gsize at;
	guint n_listed;
	guint n_channels;
	guint major;
	guint n_streams;
	guint uv_slot;
	guint color_slot;
	guint i;
	gint64 compression;
	gint64 count;

	g_return_val_if_fail(value != NULL, NULL);

	mesh = g_new0(LfUnityMesh, 1);
	mesh->ref_count = 1;
	mesh->name = lf_unity_value_dup_string(value, "m_Name");
	if (mesh->name == NULL)
		mesh->name = g_strdup("");
	major = unity_major(unity_version);

	/* --- the vertex buffer: inline, or streamed from the .resS --- */
	vertex_bytes = lf_unity_value_get_bytes(value, "m_VertexData/m_DataSize");
	if (vertex_bytes == NULL || g_bytes_get_size(vertex_bytes) == 0)
		vertex_bytes = stream;
	count = lf_unity_value_get_int(value, "m_VertexData/m_VertexCount", 0);
	compression = lf_unity_value_get_int(value, "m_MeshCompression", 0);
	if (count > 0 && (vertex_bytes == NULL || g_bytes_get_size(vertex_bytes) == 0)) {
		if (compression != 0)
			g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
			            "mesh %s is compressed (m_MeshCompression %" G_GINT64_FORMAT
			            "); compressed meshes are not read", mesh->name, compression);
		else
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "mesh %s lists %" G_GINT64_FORMAT " vertices but has no vertex data",
			            mesh->name, count);
		return NULL;
	}
	if (count < 0 || (guint64)count > MAX_VERTICES) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "mesh %s: implausible vertex count %" G_GINT64_FORMAT, mesh->name, count);
		return NULL;
	}
	mesh->n_vertices = (guint)count;
	data = vertex_bytes != NULL ? (const guint8 *)g_bytes_get_data(vertex_bytes, &length) : NULL;
	if (data == NULL)
		length = 0;

	/* --- channels and stream layout --- */
	memset(channels, 0, sizeof(channels));
	n_listed = read_channels(value, major, channels);
	n_channels = MIN(n_listed, 14u);
	if (mesh->n_vertices > 0 && (n_channels == 0 || channels[CHANNEL_VERTEX].dimension < 3)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "mesh %s has no three-component vertex channel", mesh->name);
		return NULL;
	}
	/* 14 channels: vertex, normal, tangent, colour, uv0 ... (2018+);
	 * 8: vertex, normal, colour, uv0 .. uv3, tangent (Unity 5, 2017) */
	if (n_listed >= 14) {
		color_slot = 3;
		uv_slot = 4;
	} else {
		color_slot = 2;
		uv_slot = 3;
	}
	n_streams = 0;
	memset(stream_strides, 0, sizeof(stream_strides));
	for (i = 0; i < n_channels; i++) {
		guint size;

		if (channels[i].dimension == 0)
			continue;
		if (channels[i].stream < 0 || channels[i].stream >= 8) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "mesh %s: channel %u names stream %d", mesh->name, i, channels[i].stream);
			return NULL;
		}
		size = format_size(channels[i].format);
		stream_strides[channels[i].stream] += size * channels[i].dimension;
		n_streams = MAX(n_streams, (guint)channels[i].stream + 1);
	}
	at = 0;
	for (i = 0; i < n_streams; i++) {
		stream_offsets[i] = at;
		at += (gsize)stream_strides[i] * mesh->n_vertices;
		at = (at + 15) & ~(gsize)15;
	}

	/* --- the channels librefall draws --- */
	if (mesh->n_vertices > 0) {
		mesh->positions = g_new0(gfloat, (gsize)mesh->n_vertices * 3);
		if (!decode_channel(&channels[CHANNEL_VERTEX], data, length, stream_offsets,
		                    stream_strides, n_streams, mesh->n_vertices, 3, mesh->positions,
		                    "vertex", error)) {
			g_prefix_error(error, "%s: ", mesh->name);
			return NULL;
		}
		for (i = 0; i < mesh->n_vertices * 3; i++) {
			if (!isfinite(mesh->positions[i])) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "mesh %s has a vertex that is not a number", mesh->name);
				return NULL;
			}
		}
		if (n_channels > CHANNEL_NORMAL && channels[CHANNEL_NORMAL].dimension >= 3) {
			mesh->normals = g_new0(gfloat, (gsize)mesh->n_vertices * 3);
			if (!decode_channel(&channels[CHANNEL_NORMAL], data, length, stream_offsets,
			                    stream_strides, n_streams, mesh->n_vertices, 3, mesh->normals,
			                    "normal", error)) {
				g_prefix_error(error, "%s: ", mesh->name);
				return NULL;
			}
		}
		if (n_channels > uv_slot && channels[uv_slot].dimension >= 2) {
			mesh->uvs = g_new0(gfloat, (gsize)mesh->n_vertices * 2);
			if (!decode_channel(&channels[uv_slot], data, length, stream_offsets, stream_strides,
			                    n_streams, mesh->n_vertices, 2, mesh->uvs, "uv", error)) {
				g_prefix_error(error, "%s: ", mesh->name);
				return NULL;
			}
		}
		if (n_channels > color_slot && channels[color_slot].dimension >= 3) {
			g_autofree gfloat *rgba = NULL;
			gboolean bytes;
			guint v;

			rgba = g_new0(gfloat, (gsize)mesh->n_vertices * 4);
			for (v = 0; v < mesh->n_vertices; v++)
				rgba[v * 4 + 3] = 1.0f;   /* RGB colours are opaque */
			if (!decode_channel(&channels[color_slot], data, length, stream_offsets,
			                    stream_strides, n_streams, mesh->n_vertices, 4, rgba, "colour",
			                    error)) {
				g_prefix_error(error, "%s: ", mesh->name);
				return NULL;
			}
			bytes = channels[color_slot].format == FORMAT_UINT8;
			mesh->colors = g_new(guint8, (gsize)mesh->n_vertices * 4);
			for (v = 0; v < mesh->n_vertices * 4; v++) {
				gfloat c;

				c = bytes ? rgba[v] / 255.0f : rgba[v];
				mesh->colors[v] = (guint8)(CLAMP(c, 0.0f, 1.0f) * 255.0f + 0.5f);
			}
		}
	}

	/* --- index buffer and submeshes --- */
	mesh->wide_indices = lf_unity_value_get_int(value, "m_IndexFormat", 0) == 1;
	index_bytes = lf_unity_value_get_bytes(value, "m_IndexBuffer");
	indices = index_bytes != NULL ? (const guint8 *)g_bytes_get_data(index_bytes, &index_size) : NULL;
	if (indices == NULL)
		index_size = 0;
	subs = lf_unity_value_get(value, "m_SubMeshes");
	if (subs == NULL || subs->kind != LF_UNITY_VALUE_ARRAY) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "mesh %s has no submesh list",
		            mesh->name);
		return NULL;
	}
	mesh->n_submeshes = subs->children->len;
	mesh->submeshes = g_new0(LfUnitySubmesh, MAX(mesh->n_submeshes, 1u));
	for (i = 0; i < mesh->n_submeshes; i++) {
		if (!read_submesh((LfUnityValue *)g_ptr_array_index(subs->children, i), i, indices,
		                  index_size, mesh->wide_indices, mesh->n_vertices, &mesh->submeshes[i],
		                  error)) {
			g_prefix_error(error, "mesh %s: ", mesh->name);
			return NULL;
		}
		mesh->n_triangles += mesh->submeshes[i].n_indices / 3;
	}
	return (LfUnityMesh *)g_steal_pointer(&mesh);
}
