/*
 * lf-unity-compress.c - UnityFS block decompression, the endian-aware
 * reader and Unity's common type tree strings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LZ4 and LZ4HC blocks share one decoder (LZ4HC only differs when
 * compressing) through liblz4; LZMA blocks are the LZMA1 "alone" format
 * without its 8-byte size field (Unity knows the size from the blocks
 * info), so the decoder is fed a reconstructed 13-byte header first.
 * Both libraries are optional (LF_HAS_LZ4 / LF_HAS_LZMA from config.mk).
 */

#include "librefall.h"
#include "formats/lf-unity-private.h"

#include <string.h>

#ifdef LF_HAS_LZ4
#include <lz4.h>
#endif
#ifdef LF_HAS_LZMA
#include <lzma.h>
#endif

const gchar *
lf_unity_compression_name(guint method)
{
	switch (method) {
	case LF_UNITY_COMPRESSION_NONE:  return "none";
	case LF_UNITY_COMPRESSION_LZMA:  return "lzma";
	case LF_UNITY_COMPRESSION_LZ4:   return "lz4";
	case LF_UNITY_COMPRESSION_LZ4HC: return "lz4hc";
	default:                         return "unknown";
	}
}

gboolean
lf_unity_compression_available(guint method)
{
	switch (method) {
	case LF_UNITY_COMPRESSION_NONE:
		return TRUE;
	case LF_UNITY_COMPRESSION_LZ4:
	case LF_UNITY_COMPRESSION_LZ4HC:
#ifdef LF_HAS_LZ4
		return TRUE;
#else
		return FALSE;
#endif
	case LF_UNITY_COMPRESSION_LZMA:
#ifdef LF_HAS_LZMA
		return TRUE;
#else
		return FALSE;
#endif
	default:
		return FALSE;
	}
}

#ifdef LF_HAS_LZ4
static GBytes *
decompress_lz4(
	const guint8  *src,
	gsize          src_length,
	gsize          dst_length,
	GError       **error
){
	guint8 *dst;
	int got;

	if (src_length > G_MAXINT || dst_length > G_MAXINT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "LZ4 block too large (%" G_GSIZE_FORMAT " bytes)", dst_length);
		return NULL;
	}
	dst = (guint8 *)g_malloc(dst_length > 0 ? dst_length : 1);
	got = LZ4_decompress_safe((const char *)src, (char *)dst, (int)src_length, (int)dst_length);
	if (got < 0 || (gsize)got != dst_length) {
		g_free(dst);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "corrupt LZ4 block (%d of %" G_GSIZE_FORMAT " bytes decoded)",
		            got, dst_length);
		return NULL;
	}
	return g_bytes_new_take(dst, dst_length);
}
#endif

#ifdef LF_HAS_LZMA
static GBytes *
decompress_lzma(
	const guint8  *src,
	gsize          src_length,
	gsize          dst_length,
	GError       **error
){
	lzma_stream stream = LZMA_STREAM_INIT;
	guint8 header[13];
	guint8 *dst;
	lzma_ret ret;
	guint i;

	/* 5 bytes of properties (lc/lp/pb and the dictionary size) */
	if (src_length < 5) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "LZMA block shorter than its properties");
		return NULL;
	}
	memcpy(header, src, 5);
	for (i = 0; i < 8; i++)
		header[5 + i] = (guint8)(((guint64)dst_length >> (8 * i)) & 0xff);

	if (lzma_alone_decoder(&stream, G_MAXUINT64) != LZMA_OK) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "cannot start the LZMA decoder");
		return NULL;
	}

	dst = (guint8 *)g_malloc(dst_length > 0 ? dst_length : 1);
	stream.next_out = dst;
	stream.avail_out = dst_length;

	/* the reconstructed header, then the stream itself */
	stream.next_in = header;
	stream.avail_in = sizeof(header);
	ret = lzma_code(&stream, LZMA_RUN);
	if (ret == LZMA_OK) {
		stream.next_in = src + 5;
		stream.avail_in = src_length - 5;
		/*
		 * a known size ends the stream once the output is full; whether an
		 * end marker follows does not matter, the size is authoritative
		 */
		do {
			ret = lzma_code(&stream, LZMA_FINISH);
		} while (ret == LZMA_OK && stream.avail_out > 0);
	}
	lzma_end(&stream);

	if ((ret != LZMA_STREAM_END && ret != LZMA_OK) || stream.avail_out != 0) {
		g_free(dst);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "corrupt LZMA block (liblzma status %d, %" G_GSIZE_FORMAT " of %"
		            G_GSIZE_FORMAT " bytes decoded)", (gint)ret,
		            dst_length - (gsize)stream.avail_out, dst_length);
		return NULL;
	}
	return g_bytes_new_take(dst, dst_length);
}
#endif

GBytes *
lf_unity_decompress(
	guint          method,
	const guint8  *src,
	gsize          src_length,
	gsize          dst_length,
	GError       **error
){
	switch (method) {
	case LF_UNITY_COMPRESSION_NONE:
		if (src_length != dst_length) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "stored block of %" G_GSIZE_FORMAT " bytes claims %" G_GSIZE_FORMAT,
			            src_length, dst_length);
			return NULL;
		}
		return g_bytes_new(src, src_length);
	case LF_UNITY_COMPRESSION_LZ4:
	case LF_UNITY_COMPRESSION_LZ4HC:
#ifdef LF_HAS_LZ4
		return decompress_lz4(src, src_length, dst_length, error);
#else
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "LZ4 compressed bundle, but this build has no liblz4 (Fedora: lz4-devel)");
		return NULL;
#endif
	case LF_UNITY_COMPRESSION_LZMA:
#ifdef LF_HAS_LZMA
		return decompress_lzma(src, src_length, dst_length, error);
#else
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "LZMA compressed bundle, but this build has no liblzma (Fedora: xz-devel)");
		return NULL;
#endif
	default:
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "unknown UnityFS compression %u", method);
		return NULL;
	}
}

/* ------------------------------------------------------------------ */
/* reader                                                             */
/* ------------------------------------------------------------------ */

void
lf_unity_reader_init(
	LfUnityReader *r,
	const guint8  *data,
	gsize          length,
	gboolean       big_endian
){
	r->data = data;
	r->length = length;
	r->pos = 0;
	r->big_endian = big_endian;
	r->failed = FALSE;
	r->owner = NULL;
	r->owner_offset = 0;
}

gboolean
lf_unity_reader_seek(
	LfUnityReader *r,
	gsize          pos
){
	if (pos > r->length) {
		r->failed = TRUE;
		return FALSE;
	}
	r->pos = pos;
	return TRUE;
}

gboolean
lf_unity_reader_skip(
	LfUnityReader *r,
	gsize          count
){
	if (r->failed || count > r->length - r->pos) {
		r->failed = TRUE;
		return FALSE;
	}
	r->pos += count;
	return TRUE;
}

void
lf_unity_reader_align(
	LfUnityReader *r,
	gsize          alignment
){
	gsize pad;

	pad = (alignment - (r->pos % alignment)) % alignment;
	/* padding past the end is tolerated only up to the end itself */
	if (pad > r->length - r->pos)
		r->pos = r->length;
	else
		r->pos += pad;
}

const guint8 *
lf_unity_reader_bytes(
	LfUnityReader *r,
	gsize          count
){
	const guint8 *p;

	if (r->failed || count > r->length - r->pos) {
		r->failed = TRUE;
		return NULL;
	}
	p = r->data + r->pos;
	r->pos += count;
	return p;
}

/* reads @n bytes as an integer in the reader's byte order */
static guint64
read_uint(
	LfUnityReader *r,
	guint          n
){
	const guint8 *p;
	guint64 v;
	guint i;

	p = lf_unity_reader_bytes(r, n);
	if (p == NULL)
		return 0;
	v = 0;
	for (i = 0; i < n; i++) {
		if (r->big_endian)
			v = (v << 8) | (guint64)p[i];
		else
			v |= (guint64)p[i] << (8 * i);
	}
	return v;
}

guint8
lf_unity_reader_u8(LfUnityReader *r)
{
	return (guint8)read_uint(r, 1);
}

guint16
lf_unity_reader_u16(LfUnityReader *r)
{
	return (guint16)read_uint(r, 2);
}

guint32
lf_unity_reader_u32(LfUnityReader *r)
{
	return (guint32)read_uint(r, 4);
}

guint64
lf_unity_reader_u64(LfUnityReader *r)
{
	return read_uint(r, 8);
}

gchar *
lf_unity_reader_cstring(LfUnityReader *r)
{
	const guint8 *start;
	const guint8 *nul;
	gsize n;

	if (r->failed || r->pos >= r->length) {
		r->failed = TRUE;
		return NULL;
	}
	start = r->data + r->pos;
	nul = (const guint8 *)memchr(start, 0, r->length - r->pos);
	if (nul == NULL) {
		r->failed = TRUE;
		return NULL;
	}
	n = (gsize)(nul - start);
	r->pos += n + 1;
	return g_strndup((const gchar *)start, n);
}

/* ------------------------------------------------------------------ */
/* common strings                                                     */
/* ------------------------------------------------------------------ */

/*
 * Unity's CommonString table, in order: each string's offset is the sum
 * of the lengths (with NUL) of the strings before it, so the table is
 * the list itself.  Type trees refer to these with bit 31 set.
 */
static const gchar * const common_strings[] = {
	"AABB", "AnimationClip", "AnimationCurve", "AnimationState", "Array", "Base",
	"BitField", "bitset", "bool", "char", "ColorRGBA", "Component", "data", "deque",
	"double", "dynamic_array", "FastPropertyName", "first", "float", "Font",
	"GameObject", "Generic Mono", "GradientNEW", "GUID", "GUIStyle", "int", "list",
	"long long", "map", "Matrix4x4f", "MdFour", "MonoBehaviour", "MonoScript",
	"m_ByteSize", "m_Curve", "m_EditorClassIdentifier", "m_EditorHideFlags",
	"m_Enabled", "m_ExtensionPtr", "m_GameObject", "m_Index", "m_IsArray",
	"m_IsStatic", "m_MetaFlag", "m_Name", "m_ObjectHideFlags", "m_PrefabInternal",
	"m_PrefabParentObject", "m_Script", "m_StaticEditorFlags", "m_Type", "m_Version",
	"Object", "pair", "PPtr<Component>", "PPtr<GameObject>", "PPtr<Material>",
	"PPtr<MonoBehaviour>", "PPtr<MonoScript>", "PPtr<Object>", "PPtr<Prefab>",
	"PPtr<Sprite>", "PPtr<TextAsset>", "PPtr<Texture>", "PPtr<Texture2D>",
	"PPtr<Transform>", "Prefab", "Quaternionf", "Rectf", "RectInt", "RectOffset",
	"second", "set", "short", "size", "SInt16", "SInt32", "SInt64", "SInt8",
	"staticvector", "string", "TextAsset", "TextMesh", "Texture", "Texture2D",
	"Transform", "TypelessData", "UInt16", "UInt32", "UInt64", "UInt8",
	"unsigned int", "unsigned long long", "unsigned short", "vector", "Vector2f",
	"Vector3f", "Vector4f", "m_ScriptingClassIdentifier", "Gradient", "Type*",
	"int2_storage", "int3_storage", "BoundsInt", "m_CorrespondingSourceObject",
	"m_PrefabInstance", "m_PrefabAsset", "FileSize", "Hash128", NULL
};

const gchar *
lf_unity_common_string(guint32 offset)
{
	guint32 at;
	guint i;

	at = 0;
	for (i = 0; common_strings[i] != NULL; i++) {
		if (at == offset)
			return common_strings[i];
		if (at > offset)
			return NULL;
		at += (guint32)strlen(common_strings[i]) + 1;
	}
	return NULL;
}

gint
lf_unity_common_string_offset(const gchar *name)
{
	guint32 at;
	guint i;

	at = 0;
	for (i = 0; common_strings[i] != NULL; i++) {
		if (strcmp(common_strings[i], name) == 0)
			return (gint)at;
		at += (guint32)strlen(common_strings[i]) + 1;
	}
	return -1;
}

const gchar *
lf_unity_class_name(gint32 class_id)
{
	switch (class_id) {
	case 1:   return "GameObject";
	case 4:   return "Transform";
	case 21:  return "Material";
	case 23:  return "MeshRenderer";
	case 28:  return "Texture2D";
	case 33:  return "MeshFilter";
	case 43:  return "Mesh";
	case 48:  return "Shader";
	case 49:  return "TextAsset";
	case 83:  return "AudioClip";
	case 114: return "MonoBehaviour";
	case 115: return "MonoScript";
	case 82:  return "AudioSource";
	case 95:  return "Animator";
	case 108: return "Light";
	case 111: return "Animation";
	case 135: return "SphereCollider";
	case 136: return "CapsuleCollider";
	case 137: return "SkinnedMeshRenderer";
	case 198: return "ParticleSystem";
	case 199: return "ParticleSystemRenderer";
	case 212: return "SpriteRenderer";
	case 224: return "RectTransform";
	case 64:  return "MeshCollider";
	case 65:  return "BoxCollider";
	case 128: return "Font";
	case 142: return "AssetBundle";
	case 213: return "Sprite";
	default:  return NULL;
	}
}
