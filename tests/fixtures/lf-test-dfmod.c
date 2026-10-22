/*
 * lf-test-dfmod.c - synthetic UnityFS / .dfmod bundles for the tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The writer mirrors the reader's documentation (docs/formats/dfmod.org):
 * type trees use the common string table for the names Unity keeps
 * there (int, string, m_Name, Array, size, data ...) and the local
 * buffer for the rest, so both paths of the reader are exercised.
 */

#include "lf-test-dfmod.h"

#include <librefall.h>
#include "formats/lf-unity-private.h"

#include <string.h>

#ifdef LF_HAS_LZ4
#include <lz4.h>
#include <lz4hc.h>
#endif
#ifdef LF_HAS_LZMA
#include <lzma.h>
#endif

/* ------------------------------------------------------------------ */
/* byte helpers                                                       */
/* ------------------------------------------------------------------ */

static void
put(GByteArray *b, guint64 v, guint n, gboolean be)
{
	guint8 p[8];
	guint i;

	for (i = 0; i < n; i++)
		p[be ? n - 1 - i : i] = (guint8)((v >> (8 * i)) & 0xff);
	g_byte_array_append(b, p, n);
}

static void
put_cstr(GByteArray *b, const gchar *s)
{
	g_byte_array_append(b, (const guint8 *)s, (guint)strlen(s) + 1);
}

static void
align(GByteArray *b, guint to)
{
	static const guint8 zero[16] = { 0 };

	while (b->len % to != 0)
		g_byte_array_append(b, zero, 1);
	(void)zero;
}

/* an aligned Unity string: length, bytes, pad to 4 */
static void
put_ustr(GByteArray *b, const gchar *s, gsize n)
{
	put(b, (guint64)n, 4, FALSE);
	g_byte_array_append(b, (const guint8 *)s, (guint)n);
	align(b, 4);
}

/* ------------------------------------------------------------------ */
/* type trees                                                         */
/* ------------------------------------------------------------------ */

typedef struct {
	GByteArray *nodes;
	GByteArray *strings;
	guint       count;
	guint32     version;
} Tree;

static void
tree_init(Tree *t, guint32 version)
{
	t->nodes = g_byte_array_new();
	t->strings = g_byte_array_new();
	t->count = 0;
	t->version = version;
}

/* a string offset: common table when known, else the local buffer */
static guint32
tree_str(Tree *t, const gchar *s)
{
	gint common;
	guint32 at;

	common = lf_unity_common_string_offset(s);
	if (common >= 0)
		return (guint32)common | LF_UNITY_COMMON_STRING_BIT;
	at = t->strings->len;
	put_cstr(t->strings, s);
	return at;
}

static void
node(Tree *t, guint level, const gchar *type, const gchar *name, gint32 size,
     guint8 flags, guint32 meta)
{
	put(t->nodes, 1, 2, FALSE);           /* m_Version */
	put(t->nodes, level, 1, FALSE);
	put(t->nodes, flags, 1, FALSE);
	put(t->nodes, tree_str(t, type), 4, FALSE);
	put(t->nodes, tree_str(t, name), 4, FALSE);
	put(t->nodes, (guint32)size, 4, FALSE);
	put(t->nodes, t->count, 4, FALSE);    /* m_Index */
	put(t->nodes, meta, 4, FALSE);
	if (t->version >= 19)
		put(t->nodes, 0, 8, FALSE);
	t->count++;
}

static void
n_int(Tree *t, guint level, const gchar *name)
{
	node(t, level, "int", name, 4, 0, 0);
}

static void
n_string(Tree *t, guint level, const gchar *name)
{
	node(t, level, "string", name, -1, 0, 0x8000);
	node(t, level + 1, "Array", "Array", -1, 1, 0x4001);
	node(t, level + 2, "int", "size", 4, 0, 1);
	node(t, level + 2, "char", "data", 1, 0, 1);
}

static void
n_pptr(Tree *t, guint level, const gchar *name)
{
	node(t, level, "PPtr<Object>", name, 12, 0, 0);
	n_int(t, level + 1, "m_FileID");
	node(t, level + 1, "SInt64", "m_PathID", 8, 0, 0);
}

static void
n_float(Tree *t, guint level, const gchar *name)
{
	node(t, level, "float", name, 4, 0, 0);
}

/* a bool / UInt8; @align: the stream aligns to 4 after it */
static void
n_byte(Tree *t, guint level, const gchar *type, const gchar *name, gboolean align_after)
{
	node(t, level, type, name, 1, 0, align_after ? 0x4000 : 0);
}

/* a struct of float fields (Vector3f x y z, ColorRGBA r g b a ...) */
static void
n_floats(Tree *t, guint level, const gchar *type, const gchar *name, const gchar *fields)
{
	guint i;

	node(t, level, type, name, (gint32)(4 * strlen(fields)), 0, 0);
	for (i = 0; fields[i] != '\0'; i++) {
		gchar f[2];

		f[0] = fields[i];
		f[1] = '\0';
		n_float(t, level + 1, f);
	}
}

/* a vector of PPtrs */
static void
n_pptr_vector(Tree *t, guint level, const gchar *name)
{
	node(t, level, "vector", name, -1, 0, 0x8000);
	node(t, level + 1, "Array", "Array", -1, 1, 0x4000);
	n_int(t, level + 2, "size");
	n_pptr(t, level + 2, "data");
}

/* a vector of one-byte leaves (an index buffer) */
static void
n_byte_vector(Tree *t, guint level, const gchar *name)
{
	node(t, level, "vector", name, -1, 0, 0x8000);
	node(t, level + 1, "Array", "Array", -1, 1, 0x4000);
	n_int(t, level + 2, "size");
	node(t, level + 2, "UInt8", "data", 1, 0, 0);
}

static void
tree_blob(Tree *t, GByteArray *out)
{
	put(out, t->count, 4, FALSE);
	put(out, t->strings->len, 4, FALSE);
	g_byte_array_append(out, t->nodes->data, t->nodes->len);
	g_byte_array_append(out, t->strings->data, t->strings->len);
	g_byte_array_unref(t->nodes);
	g_byte_array_unref(t->strings);
}

/* the CustomDoor MonoBehaviour's own type (a second class 114 type with
 * another script's fields; written as 114) */
#define CUSTOM_DOOR_TYPE (1114)

/* the type trees, one per class, in the order of class_ids below */
static const gint32 class_ids[] = { 142, 28, 49, 83, 115, 187, 43, 1, 4, 33, 23, 21, 64, 65, 114,
                                    135, 136, 198, 199, CUSTOM_DOOR_TYPE };

/* --- the pack-gaps unit: the particle system's fields --- */

/* AnimationCurve: Keyframes (time, value, inSlope, outSlope) */
static void
n_curve(Tree *t, guint level, const gchar *name)
{
	node(t, level, "AnimationCurve", name, -1, 0, 0);
	node(t, level + 1, "vector", "m_Curve", -1, 0, 0x8000);
	node(t, level + 2, "Array", "Array", -1, 1, 0x4000);
	n_int(t, level + 3, "size");
	node(t, level + 3, "Keyframe", "data", 16, 0, 0);
	n_float(t, level + 4, "time");
	n_float(t, level + 4, "value");
	n_float(t, level + 4, "inSlope");
	n_float(t, level + 4, "outSlope");
	n_int(t, level + 1, "m_PreInfinity");
	n_int(t, level + 1, "m_PostInfinity");
	n_int(t, level + 1, "m_RotationOrder");
}

/* MinMaxCurve: minMaxState (aligned), scalar, minScalar, the two curves */
static void
n_mmc(Tree *t, guint level, const gchar *name)
{
	node(t, level, "MinMaxCurve", name, -1, 0, 0);
	node(t, level + 1, "UInt16", "minMaxState", 2, 0, 0x4000);
	n_float(t, level + 1, "scalar");
	n_float(t, level + 1, "minScalar");
	n_curve(t, level + 1, "maxCurve");
	n_curve(t, level + 1, "minCurve");
}

/* Gradient: eight keys, their colour and alpha times, the mode and counts */
static void
n_gradient(Tree *t, guint level, const gchar *name)
{
	guint i;

	node(t, level, "Gradient", name, -1, 0, 0);
	for (i = 0; i < 8; i++) {
		gchar key[8];

		g_snprintf(key, sizeof(key), "key%u", i);
		n_floats(t, level + 1, "ColorRGBA", g_intern_string(key), "rgba");
	}
	for (i = 0; i < 8; i++) {
		gchar key[8];

		g_snprintf(key, sizeof(key), "ctime%u", i);
		node(t, level + 1, "UInt16", g_intern_string(key), 2, 0, 0);
	}
	for (i = 0; i < 8; i++) {
		gchar key[8];

		g_snprintf(key, sizeof(key), "atime%u", i);
		node(t, level + 1, "UInt16", g_intern_string(key), 2, 0, 0);
	}
	n_int(t, level + 1, "m_Mode");
	n_byte(t, level + 1, "UInt8", "m_NumColorKeys", FALSE);
	n_byte(t, level + 1, "UInt8", "m_NumAlphaKeys", TRUE);
}

/* MinMaxGradient: minMaxState (aligned), two colours, two gradients */
static void
n_mmg(Tree *t, guint level, const gchar *name)
{
	node(t, level, "MinMaxGradient", name, -1, 0, 0);
	node(t, level + 1, "UInt16", "minMaxState", 2, 0, 0x4000);
	n_floats(t, level + 1, "ColorRGBA", "minColor", "rgba");
	n_floats(t, level + 1, "ColorRGBA", "maxColor", "rgba");
	n_gradient(t, level + 1, "maxGradient");
	n_gradient(t, level + 1, "minGradient");
}

/* a module: its enabled flag (aligned) first */
static void
n_module(Tree *t, guint level, const gchar *type)
{
	node(t, level, type, type, -1, 0, 0);
	n_byte(t, level + 1, "bool", "enabled", TRUE);
}

static void
write_tree(gint32 class_id, guint32 version, GByteArray *out)
{
	Tree t;

	tree_init(&t, version);
	switch (class_id) {
	case 142:
		node(&t, 0, "AssetBundle", "Base", -1, 0, 0x8000);
		n_string(&t, 1, "m_Name");
		node(&t, 1, "vector", "m_PreloadTable", -1, 0, 0x8000);
		node(&t, 2, "Array", "Array", -1, 1, 0x4000);
		n_int(&t, 3, "size");
		n_pptr(&t, 3, "data");
		node(&t, 1, "map", "m_Container", -1, 0, 0x8000);
		node(&t, 2, "Array", "Array", -1, 1, 0x4000);
		n_int(&t, 3, "size");
		node(&t, 3, "pair", "data", -1, 0, 0);
		n_string(&t, 4, "first");
		node(&t, 4, "AssetInfo", "second", -1, 0, 0);
		n_int(&t, 5, "preloadIndex");
		n_int(&t, 5, "preloadSize");
		n_pptr(&t, 5, "asset");
		node(&t, 1, "unsigned int", "m_RuntimeCompatibility", 4, 0, 0);
		n_string(&t, 1, "m_AssetBundleName");
		node(&t, 1, "bool", "m_IsStreamedSceneAssetBundle", 1, 0, 0x4000);
		break;
	case 28:
		node(&t, 0, "Texture2D", "Base", -1, 0, 0x8000);
		n_string(&t, 1, "m_Name");
		n_int(&t, 1, "m_ForcedFallbackFormat");
		node(&t, 1, "bool", "m_DownscaleFallback", 1, 0, 0x4000);
		n_int(&t, 1, "m_Width");
		n_int(&t, 1, "m_Height");
		n_int(&t, 1, "m_CompleteImageSize");
		n_int(&t, 1, "m_TextureFormat");
		n_int(&t, 1, "m_MipCount");
		node(&t, 1, "bool", "m_IsReadable", 1, 0, 0);
		node(&t, 1, "bool", "m_StreamingMipmaps", 1, 0, 0x4000);
		n_int(&t, 1, "m_ImageCount");
		n_int(&t, 1, "m_TextureDimension");
		node(&t, 1, "GLTextureSettings", "m_TextureSettings", -1, 0, 0);
		n_int(&t, 2, "m_FilterMode");
		n_int(&t, 2, "m_Aniso");
		node(&t, 2, "float", "m_MipBias", 4, 0, 0);
		n_int(&t, 2, "m_WrapU");
		n_int(&t, 1, "m_LightmapFormat");
		n_int(&t, 1, "m_ColorSpace");
		node(&t, 1, "TypelessData", "image data", -1, 0, 0x4001);
		n_int(&t, 2, "size");
		node(&t, 2, "UInt8", "data", 1, 0, 1);
		node(&t, 1, "StreamingInfo", "m_StreamData", -1, 0, 0);
		node(&t, 2, "unsigned int", "offset", 4, 0, 0);
		node(&t, 2, "unsigned int", "size", 4, 0, 0);
		n_string(&t, 2, "path");
		break;
	case 49:
		node(&t, 0, "TextAsset", "Base", -1, 0, 0x8000);
		n_string(&t, 1, "m_Name");
		n_string(&t, 1, "m_Script");
		break;
	case 83:
		node(&t, 0, "AudioClip", "Base", -1, 0, 0x8000);
		n_string(&t, 1, "m_Name");
		n_int(&t, 1, "m_LoadType");
		n_int(&t, 1, "m_Channels");
		n_int(&t, 1, "m_Frequency");
		n_int(&t, 1, "m_BitsPerSample");
		node(&t, 1, "float", "m_Length", 4, 0, 0);
		node(&t, 1, "bool", "m_IsTrackerFormat", 1, 0, 0);
		node(&t, 1, "bool", "m_Ambisonic", 1, 0, 0x4000);
		n_int(&t, 1, "m_SubsoundIndex");
		node(&t, 1, "bool", "m_PreloadAudioData", 1, 0, 0);
		node(&t, 1, "bool", "m_LoadInBackground", 1, 0, 0);
		node(&t, 1, "bool", "m_Legacy3D", 1, 0, 0x4000);
		node(&t, 1, "StreamedResource", "m_Resource", -1, 0, 0);
		n_string(&t, 2, "m_Source");
		node(&t, 2, "UInt64", "m_Offset", 8, 0, 0);
		node(&t, 2, "UInt64", "m_Size", 8, 0, 0);
		n_int(&t, 1, "m_CompressionFormat");
		break;
	case 187:
		node(&t, 0, "Texture2DArray", "Base", -1, 0, 0x8000);
		n_string(&t, 1, "m_Name");
		n_int(&t, 1, "m_ColorSpace");
		n_int(&t, 1, "m_Format");
		n_int(&t, 1, "m_Width");
		n_int(&t, 1, "m_Height");
		n_int(&t, 1, "m_Depth");
		n_int(&t, 1, "m_MipCount");
		node(&t, 1, "unsigned int", "m_DataSize", 4, 0, 0);
		node(&t, 1, "GLTextureSettings", "m_TextureSettings", -1, 0, 0);
		n_int(&t, 2, "m_FilterMode");
		n_int(&t, 2, "m_Aniso");
		node(&t, 2, "float", "m_MipBias", 4, 0, 0);
		n_int(&t, 2, "m_WrapU");
		n_int(&t, 1, "m_UsageMode");
		node(&t, 1, "bool", "m_IsReadable", 1, 0, 0x4000);
		node(&t, 1, "TypelessData", "image data", -1, 0, 0x4001);
		n_int(&t, 2, "size");
		node(&t, 2, "UInt8", "data", 1, 0, 1);
		node(&t, 1, "StreamingInfo", "m_StreamData", -1, 0, 0);
		node(&t, 2, "unsigned int", "offset", 4, 0, 0);
		node(&t, 2, "unsigned int", "size", 4, 0, 0);
		n_string(&t, 2, "path");
		break;
	case 115:
		node(&t, 0, "MonoScript", "Base", -1, 0, 0x8000);
		n_string(&t, 1, "m_Name");
		n_int(&t, 1, "m_ExecutionOrder");
		n_string(&t, 1, "m_ClassName");
		break;
	case 1:
		node(&t, 0, "GameObject", "Base", -1, 0, 0x8000);
		node(&t, 1, "vector", "m_Component", -1, 0, 0x8000);
		node(&t, 2, "Array", "Array", -1, 1, 0x4000);
		n_int(&t, 3, "size");
		node(&t, 3, "ComponentPair", "data", 12, 0, 0);
		n_pptr(&t, 4, "component");
		node(&t, 1, "unsigned int", "m_Layer", 4, 0, 0);
		n_string(&t, 1, "m_Name");
		node(&t, 1, "UInt16", "m_Tag", 2, 0, 0);
		n_byte(&t, 1, "bool", "m_IsActive", FALSE);
		break;
	case 4:
		node(&t, 0, "Transform", "Base", -1, 0, 0x8000);
		n_pptr(&t, 1, "m_GameObject");
		n_floats(&t, 1, "Quaternionf", "m_LocalRotation", "xyzw");
		n_floats(&t, 1, "Vector3f", "m_LocalPosition", "xyz");
		n_floats(&t, 1, "Vector3f", "m_LocalScale", "xyz");
		n_pptr_vector(&t, 1, "m_Children");
		n_pptr(&t, 1, "m_Father");
		break;
	case 33:
		node(&t, 0, "MeshFilter", "Base", 24, 0, 0);
		n_pptr(&t, 1, "m_GameObject");
		n_pptr(&t, 1, "m_Mesh");
		break;
	case 23:
		node(&t, 0, "MeshRenderer", "Base", -1, 0, 0x8000);
		n_pptr(&t, 1, "m_GameObject");
		n_byte(&t, 1, "bool", "m_Enabled", TRUE);
		n_pptr_vector(&t, 1, "m_Materials");
		break;
	case 21:
		node(&t, 0, "Material", "Base", -1, 0, 0x8000);
		n_string(&t, 1, "m_Name");
		n_pptr(&t, 1, "m_Shader");
		n_string(&t, 1, "m_ShaderKeywords");
		n_int(&t, 1, "m_CustomRenderQueue");
		node(&t, 1, "UnityPropertySheet", "m_SavedProperties", -1, 0, 0x8000);
		node(&t, 2, "map", "m_TexEnvs", -1, 0, 0x8000);
		node(&t, 3, "Array", "Array", -1, 1, 0x4000);
		n_int(&t, 4, "size");
		node(&t, 4, "pair", "data", -1, 0, 0x8000);
		n_string(&t, 5, "first");
		node(&t, 5, "UnityTexEnv", "second", 28, 0, 0);
		n_pptr(&t, 6, "m_Texture");
		n_floats(&t, 6, "Vector2f", "m_Scale", "xy");
		n_floats(&t, 6, "Vector2f", "m_Offset", "xy");
		node(&t, 2, "map", "m_Floats", -1, 0, 0x8000);
		node(&t, 3, "Array", "Array", -1, 1, 0x4000);
		n_int(&t, 4, "size");
		node(&t, 4, "pair", "data", -1, 0, 0x8000);
		n_string(&t, 5, "first");
		n_float(&t, 5, "second");
		node(&t, 2, "map", "m_Colors", -1, 0, 0x8000);
		node(&t, 3, "Array", "Array", -1, 1, 0x4000);
		n_int(&t, 4, "size");
		node(&t, 4, "pair", "data", -1, 0, 0x8000);
		n_string(&t, 5, "first");
		n_floats(&t, 5, "ColorRGBA", "second", "rgba");
		break;
	case 64:
		node(&t, 0, "MeshCollider", "Base", -1, 0, 0x8000);
		n_pptr(&t, 1, "m_GameObject");
		n_pptr(&t, 1, "m_Material");
		n_byte(&t, 1, "bool", "m_IsTrigger", FALSE);
		n_byte(&t, 1, "bool", "m_Enabled", FALSE);
		n_byte(&t, 1, "bool", "m_Convex", TRUE);
		n_int(&t, 1, "m_CookingOptions");
		n_pptr(&t, 1, "m_Mesh");
		break;
	case 65:
		node(&t, 0, "BoxCollider", "Base", -1, 0, 0x8000);
		n_pptr(&t, 1, "m_GameObject");
		n_pptr(&t, 1, "m_Material");
		n_byte(&t, 1, "bool", "m_IsTrigger", FALSE);
		n_byte(&t, 1, "bool", "m_Enabled", TRUE);
		n_floats(&t, 1, "Vector3f", "m_Size", "xyz");
		n_floats(&t, 1, "Vector3f", "m_Center", "xyz");
		break;
	case 135:
		node(&t, 0, "SphereCollider", "Base", -1, 0, 0x8000);
		n_pptr(&t, 1, "m_GameObject");
		n_pptr(&t, 1, "m_Material");
		n_byte(&t, 1, "bool", "m_IsTrigger", FALSE);
		n_byte(&t, 1, "bool", "m_Enabled", TRUE);
		n_float(&t, 1, "m_Radius");
		n_floats(&t, 1, "Vector3f", "m_Center", "xyz");
		break;
	case 136:
		node(&t, 0, "CapsuleCollider", "Base", -1, 0, 0x8000);
		n_pptr(&t, 1, "m_GameObject");
		n_pptr(&t, 1, "m_Material");
		n_byte(&t, 1, "bool", "m_IsTrigger", FALSE);
		n_byte(&t, 1, "bool", "m_Enabled", TRUE);
		n_float(&t, 1, "m_Radius");
		n_float(&t, 1, "m_Height");
		n_int(&t, 1, "m_Direction");
		n_floats(&t, 1, "Vector3f", "m_Center", "xyz");
		break;
	case 198:
		node(&t, 0, "ParticleSystem", "Base", -1, 0, 0x8000);
		n_pptr(&t, 1, "m_GameObject");
		n_float(&t, 1, "lengthInSec");
		n_float(&t, 1, "simulationSpeed");
		n_byte(&t, 1, "bool", "looping", FALSE);
		n_byte(&t, 1, "bool", "prewarm", TRUE);
		n_mmc(&t, 1, "startDelay");
		n_int(&t, 1, "moveWithTransform");
		n_module(&t, 1, "InitialModule");
		n_mmc(&t, 2, "startLifetime");
		n_mmc(&t, 2, "startSpeed");
		n_mmg(&t, 2, "startColor");
		n_mmc(&t, 2, "startSize");
		n_mmc(&t, 2, "startRotation");
		n_float(&t, 2, "randomizeRotationDirection");
		n_int(&t, 2, "maxNumParticles");
		n_mmc(&t, 2, "gravityModifier");
		n_module(&t, 1, "ShapeModule");
		n_int(&t, 2, "type");
		n_float(&t, 2, "angle");
		n_float(&t, 2, "length");
		n_float(&t, 2, "radiusThickness");
		n_floats(&t, 2, "Vector3f", "m_Position", "xyz");
		n_floats(&t, 2, "Vector3f", "m_Rotation", "xyz");
		n_floats(&t, 2, "Vector3f", "m_Scale", "xyz");
		n_float(&t, 2, "randomDirectionAmount");
		n_float(&t, 2, "sphericalDirectionAmount");
		node(&t, 2, "MultiModeParameter", "radius", 8, 0, 0);
		n_float(&t, 3, "value");
		n_int(&t, 3, "mode");
		node(&t, 2, "MultiModeParameter", "arc", 8, 0, 0);
		n_float(&t, 3, "value");
		n_int(&t, 3, "mode");
		n_module(&t, 1, "EmissionModule");
		n_mmc(&t, 2, "rateOverTime");
		n_int(&t, 2, "m_BurstCount");
		n_module(&t, 1, "SizeModule");
		n_mmc(&t, 2, "curve");
		n_module(&t, 1, "ColorModule");
		n_mmg(&t, 2, "gradient");
		n_module(&t, 1, "VelocityModule");
		n_mmc(&t, 2, "x");
		n_mmc(&t, 2, "y");
		n_mmc(&t, 2, "z");
		n_mmc(&t, 2, "speedModifier");
		n_byte(&t, 2, "bool", "inWorldSpace", TRUE);
		n_module(&t, 1, "NoiseModule");
		break;
	case 199:
		node(&t, 0, "ParticleSystemRenderer", "Base", -1, 0, 0x8000);
		n_pptr(&t, 1, "m_GameObject");
		n_byte(&t, 1, "bool", "m_Enabled", TRUE);
		n_pptr_vector(&t, 1, "m_Materials");
		node(&t, 1, "UInt16", "m_RenderMode", 2, 0, 0x4000);
		break;
	case CUSTOM_DOOR_TYPE:
		/* CustomDoor's serialized fields after the MonoBehaviour's own */
		node(&t, 0, "MonoBehaviour", "Base", -1, 0, 0x8000);
		n_pptr(&t, 1, "m_GameObject");
		n_byte(&t, 1, "UInt8", "m_Enabled", TRUE);
		n_pptr(&t, 1, "m_Script");
		n_string(&t, 1, "m_Name");
		n_int(&t, 1, "DoorType");
		n_int(&t, 1, "StaticDoorCopied");
		n_byte(&t, 1, "UInt8", "DisableClassicDoors", TRUE);
		n_pptr(&t, 1, "DoorTrigger");
		break;
	case 114:
		/* a RuntimeMaterials behaviour: Unity writes the script's fields
		 * into the type tree after the MonoBehaviour's own */
		node(&t, 0, "MonoBehaviour", "Base", -1, 0, 0x8000);
		n_pptr(&t, 1, "m_GameObject");
		n_byte(&t, 1, "UInt8", "m_Enabled", TRUE);
		n_pptr(&t, 1, "m_Script");
		n_string(&t, 1, "m_Name");
		n_byte(&t, 1, "UInt8", "hasAppliedMaterials", TRUE);
		node(&t, 1, "RuntimeMaterial", "Materials", -1, 0, 0x8000);
		node(&t, 2, "Array", "Array", -1, 1, 0x8000);
		n_int(&t, 3, "size");
		node(&t, 3, "RuntimeMaterial", "data", 13, 0, 0x8000);
		n_int(&t, 4, "Index");
		n_int(&t, 4, "Archive");
		n_int(&t, 4, "Record");
		n_byte(&t, 4, "UInt8", "ApplyClimate", TRUE);
		n_byte(&t, 1, "UInt8", "UseDungeonTextureTable", TRUE);
		break;
	default:
		/* Mesh: the fields the reader decodes, in Unity 2019's order */
		node(&t, 0, "Mesh", "Base", -1, 0, 0x8000);
		n_string(&t, 1, "m_Name");
		node(&t, 1, "vector", "m_SubMeshes", -1, 0, 0x8001);
		node(&t, 2, "Array", "Array", -1, 1, 0x4001);
		n_int(&t, 3, "size");
		node(&t, 3, "SubMesh", "data", 24, 0, 1);
		node(&t, 4, "unsigned int", "firstByte", 4, 0, 1);
		node(&t, 4, "unsigned int", "indexCount", 4, 0, 1);
		n_int(&t, 4, "topology");
		node(&t, 4, "unsigned int", "baseVertex", 4, 0, 1);
		node(&t, 4, "unsigned int", "firstVertex", 4, 0, 1);
		node(&t, 4, "unsigned int", "vertexCount", 4, 0, 1);
		n_byte(&t, 1, "UInt8", "m_MeshCompression", FALSE);
		n_byte(&t, 1, "bool", "m_IsReadable", FALSE);
		n_byte(&t, 1, "bool", "m_KeepVertices", FALSE);
		n_byte(&t, 1, "bool", "m_KeepIndices", TRUE);
		n_int(&t, 1, "m_IndexFormat");
		n_byte_vector(&t, 1, "m_IndexBuffer");
		node(&t, 1, "VertexData", "m_VertexData", -1, 0, 0xc001);
		node(&t, 2, "unsigned int", "m_VertexCount", 4, 0, 1);
		node(&t, 2, "vector", "m_Channels", -1, 0, 0x8001);
		node(&t, 3, "Array", "Array", -1, 1, 0x4001);
		n_int(&t, 4, "size");
		node(&t, 4, "ChannelInfo", "data", 4, 0, 1);
		n_byte(&t, 5, "UInt8", "stream", FALSE);
		n_byte(&t, 5, "UInt8", "offset", FALSE);
		n_byte(&t, 5, "UInt8", "format", FALSE);
		n_byte(&t, 5, "UInt8", "dimension", FALSE);
		node(&t, 2, "TypelessData", "m_DataSize", -1, 1, 0x4001);
		n_int(&t, 3, "size");
		node(&t, 3, "UInt8", "data", 1, 0, 1);
		node(&t, 1, "StreamingInfo", "m_StreamData", -1, 0, 0x8000);
		node(&t, 2, "unsigned int", "offset", 4, 0, 0);
		node(&t, 2, "unsigned int", "size", 4, 0, 0);
		n_string(&t, 2, "path");
		break;
	}
	tree_blob(&t, out);
}

static guint
type_index_of(gint32 class_id)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(class_ids); i++) {
		if (class_ids[i] == class_id)
			return i;
	}
	return type_index_of(43);
}

/* ------------------------------------------------------------------ */
/* objects                                                            */
/* ------------------------------------------------------------------ */

static const gchar *CAB = "CAB-0f1e2d3c4b5a69788796a5b4c3d2e1f0";

static gint32
class_of(LfTestDfmodKind kind)
{
	switch (kind) {
	case LF_TEST_DFMOD_TEXTURE: return 28;
	case LF_TEST_DFMOD_TEXT:    return 49;
	case LF_TEST_DFMOD_AUDIO:   return 83;
	case LF_TEST_DFMOD_SCRIPT:  return 115;
	case LF_TEST_DFMOD_TEXTURE_ARRAY: return 187;
	case LF_TEST_DFMOD_GAME_OBJECT:   return 1;
	case LF_TEST_DFMOD_TRANSFORM:     return 4;
	case LF_TEST_DFMOD_MESH_FILTER:   return 33;
	case LF_TEST_DFMOD_MESH_RENDERER: return 23;
	case LF_TEST_DFMOD_MATERIAL:      return 21;
	case LF_TEST_DFMOD_MESH_COLLIDER: return 64;
	case LF_TEST_DFMOD_BOX_COLLIDER:  return 65;
	case LF_TEST_DFMOD_BEHAVIOUR:     return 114;
	case LF_TEST_DFMOD_SPHERE_COLLIDER:   return 135;
	case LF_TEST_DFMOD_CAPSULE_COLLIDER:  return 136;
	case LF_TEST_DFMOD_PARTICLE_SYSTEM:   return 198;
	case LF_TEST_DFMOD_PARTICLE_RENDERER: return 199;
	case LF_TEST_DFMOD_CUSTOM_DOOR:       return CUSTOM_DOOR_TYPE;
	default:                    return 43;
	}
}

/* a PPtr to LF_TEST_DFMOD_REF(i) (path id i + 2), null or dangling */
static void
put_pptr(GByteArray *b, gint ref)
{
	put(b, 0, 4, FALSE);
	if (ref > 0)
		put(b, (guint64)ref + 1, 8, FALSE);
	else if (ref < 0)
		put(b, 0x7fff0000u, 8, FALSE);
	else
		put(b, 0, 8, FALSE);
}

static void
put_float(GByteArray *b, gfloat f)
{
	guint32 bits;

	memcpy(&bits, &f, sizeof(bits));
	put(b, bits, 4, FALSE);
}

/* --- the pack-gaps unit: the particle system's values --- */

/* AnimationCurve of @n keys (time, value, in, out) */
static void
put_curve(GByteArray *b, const gfloat (*keys)[4], guint n)
{
	guint i;
	guint k;

	put(b, n, 4, FALSE);
	for (i = 0; i < n; i++)
		for (k = 0; k < 4; k++)
			put_float(b, keys[i][k]);
	put(b, 2, 4, FALSE);                      /* m_PreInfinity */
	put(b, 2, 4, FALSE);                      /* m_PostInfinity */
	put(b, 4, 4, FALSE);                      /* m_RotationOrder */
}

/* MinMaxCurve: @mode, the scalars, @keys as its max curve */
static void
put_mmc(GByteArray *b, guint mode, gfloat scalar, gfloat min, const gfloat (*keys)[4], guint n)
{
	put(b, mode, 2, FALSE);
	align(b, 4);
	put_float(b, scalar);
	put_float(b, min);
	put_curve(b, keys, n);
	put_curve(b, NULL, 0);
}

/* a constant MinMaxCurve */
static void
put_constant(GByteArray *b, gfloat value)
{
	put_mmc(b, 0, value, value, NULL, 0);
}

/* Gradient: two white colour keys at 0 and 1, @n alpha keys */
static void
put_gradient(GByteArray *b, const gfloat *alpha, const gfloat *atime, guint n)
{
	guint i;

	for (i = 0; i < 8; i++) {
		put_float(b, 1.0f);
		put_float(b, 1.0f);
		put_float(b, 1.0f);
		put_float(b, i < n ? alpha[i] : 1.0f);
	}
	for (i = 0; i < 8; i++)
		put(b, i == 1 ? 65535 : 0, 2, FALSE);    /* ctime */
	for (i = 0; i < 8; i++)
		put(b, i < n ? (guint64)(atime[i] * 65535.0f + 0.5f) : 0, 2, FALSE);
	put(b, 0, 4, FALSE);                      /* m_Mode: blend */
	put(b, 2, 1, FALSE);
	put(b, n > 0 ? n : 2, 1, FALSE);
	align(b, 4);
}

/* MinMaxGradient: a colour (mode 0) or the alpha gradient (mode 1) */
static void
put_mmg(GByteArray *b, guint mode, const gfloat *color, const gfloat *alpha, const gfloat *atime, guint n)
{
	static const gfloat white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	guint i;

	put(b, mode, 2, FALSE);
	align(b, 4);
	for (i = 0; i < 4; i++)
		put_float(b, white[i]);
	for (i = 0; i < 4; i++)
		put_float(b, color != NULL ? color[i] : white[i]);
	put_gradient(b, alpha, atime, n);
	put_gradient(b, NULL, NULL, 0);
}

static void
particle_object(const LfTestDfmodParticles *p, GByteArray *b)
{
	static const gfloat zero[3] = { 0.0f, 0.0f, 0.0f };
	static const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
	guint i;

	put_float(b, p->duration);
	put_float(b, p->simulation_speed);
	put(b, p->looping ? 1 : 0, 1, FALSE);
	put(b, p->prewarm ? 1 : 0, 1, FALSE);
	align(b, 4);
	put_constant(b, 0.0f);                    /* startDelay */
	put(b, p->world ? 1 : 0, 4, FALSE);
	/* InitialModule */
	put(b, 1, 1, FALSE);
	align(b, 4);
	put_constant(b, p->lifetime);
	put_constant(b, p->speed);
	put_mmg(b, 0, p->start_color, NULL, NULL, 0);
	if (p->size_min > 0.0f)
		put_mmc(b, 3, p->size, p->size_min, NULL, 0);
	else
		put_constant(b, p->size);
	put_constant(b, 0.0f);                    /* startRotation */
	put_float(b, 0.0f);
	put(b, (guint64)(guint32)(p->max_particles > 0 ? p->max_particles : 1000), 4, FALSE);
	put_constant(b, p->gravity);
	/* ShapeModule */
	put(b, p->shape >= 0 ? 1 : 0, 1, FALSE);
	align(b, 4);
	put(b, (guint64)(guint32)MAX(p->shape, 0), 4, FALSE);
	put_float(b, p->angle);
	put_float(b, 5.0f);
	put_float(b, p->radius_thickness);
	for (i = 0; i < 3; i++)
		put_float(b, zero[i]);
	for (i = 0; i < 3; i++)
		put_float(b, p->shape_rotation[i]);
	for (i = 0; i < 3; i++)
		put_float(b, one[i]);
	put_float(b, 0.0f);
	put_float(b, 0.0f);
	put_float(b, p->radius);
	put(b, 0, 4, FALSE);
	put_float(b, p->arc > 0.0f ? p->arc : 360.0f);
	put(b, 0, 4, FALSE);
	/* EmissionModule */
	put(b, 1, 1, FALSE);
	align(b, 4);
	put_constant(b, p->rate);
	put(b, 0, 4, FALSE);
	/* SizeModule */
	put(b, p->size_enabled ? 1 : 0, 1, FALSE);
	align(b, 4);
	put_mmc(b, p->n_size_keys > 0 ? 1 : 0, 1.0f, 1.0f, (const gfloat (*)[4])p->size_keys, p->n_size_keys);
	/* ColorModule */
	put(b, p->color_enabled ? 1 : 0, 1, FALSE);
	align(b, 4);
	put_mmg(b, 1, NULL, p->alpha, p->atime, p->n_alpha);
	/* VelocityModule */
	put(b, p->velocity_enabled ? 1 : 0, 1, FALSE);
	align(b, 4);
	for (i = 0; i < 3; i++)
		put_constant(b, p->velocity[i]);
	put_constant(b, 1.0f);
	put(b, p->velocity_world ? 1 : 0, 1, FALSE);
	align(b, 4);
	/* NoiseModule */
	put(b, p->noise_enabled ? 1 : 0, 1, FALSE);
	align(b, 4);
}

/* the prefab classes' fields */
static void
prefab_object(const LfTestDfmodAsset *a, GByteArray *b)
{
	guint i;

	switch (a->kind) {
	case LF_TEST_DFMOD_GAME_OBJECT:
		/* m_Name is not first: rewrite the buffer the caller started */
		g_byte_array_set_size(b, 0);
		put(b, a->n_refs, 4, FALSE);
		for (i = 0; i < a->n_refs; i++)
			put_pptr(b, a->refs[i]);
		put(b, 0, 4, FALSE);                  /* m_Layer */
		put_ustr(b, a->name, strlen(a->name));
		put(b, 0, 2, FALSE);                  /* m_Tag */
		put(b, a->inactive ? 0 : 1, 1, FALSE);
		break;
	case LF_TEST_DFMOD_TRANSFORM: {
		gfloat rot[4];
		gfloat scale[3];

		g_byte_array_set_size(b, 0);
		put_pptr(b, a->owner);
		memcpy(rot, &a->v[3], sizeof(rot));
		memcpy(scale, &a->v[7], sizeof(scale));
		if (rot[0] == 0.0f && rot[1] == 0.0f && rot[2] == 0.0f && rot[3] == 0.0f)
			rot[3] = 1.0f;
		if (scale[0] == 0.0f && scale[1] == 0.0f && scale[2] == 0.0f)
			scale[0] = scale[1] = scale[2] = 1.0f;
		for (i = 0; i < 4; i++)
			put_float(b, rot[i]);
		for (i = 0; i < 3; i++)
			put_float(b, a->v[i]);
		for (i = 0; i < 3; i++)
			put_float(b, scale[i]);
		put(b, a->n_refs, 4, FALSE);
		for (i = 0; i < a->n_refs; i++)
			put_pptr(b, a->refs[i]);
		put_pptr(b, a->father);
		break;
	}
	case LF_TEST_DFMOD_MESH_FILTER:
		g_byte_array_set_size(b, 0);
		put_pptr(b, a->owner);
		put_pptr(b, a->refs[0]);
		break;
	case LF_TEST_DFMOD_MESH_RENDERER:
		g_byte_array_set_size(b, 0);
		put_pptr(b, a->owner);
		put(b, a->inactive ? 0 : 1, 1, FALSE);
		align(b, 4);
		put(b, a->n_refs, 4, FALSE);
		for (i = 0; i < a->n_refs; i++)
			put_pptr(b, a->refs[i]);
		break;
	case LF_TEST_DFMOD_MATERIAL: {
		gboolean st;

		/* m_Name already written */
		put_pptr(b, 0);                       /* m_Shader */
		put_ustr(b, "", 0);                   /* m_ShaderKeywords */
		put(b, (guint64)(guint32)-1, 4, FALSE);
		put(b, 1, 4, FALSE);                  /* m_TexEnvs: _MainTex */
		put_ustr(b, "_MainTex", 8);
		put_pptr(b, a->refs[0]);
		st = a->v[4] != 0.0f || a->v[5] != 0.0f || a->v[6] != 0.0f || a->v[7] != 0.0f;
		put_float(b, st ? a->v[4] : 1.0f);
		put_float(b, st ? a->v[5] : 1.0f);
		put_float(b, st ? a->v[6] : 0.0f);
		put_float(b, st ? a->v[7] : 0.0f);
		/* m_Floats: _Mode, and (pack gaps) _DstBlend, _ColorMode */
		put(b, 1u + (a->dst_blend != 0 ? 1u : 0u) + (a->color_mode != 0 ? 1u : 0u), 4, FALSE);
		put_ustr(b, "_Mode", 5);
		put_float(b, (gfloat)a->format);
		if (a->dst_blend != 0) {
			put_ustr(b, "_DstBlend", 9);
			put_float(b, (gfloat)a->dst_blend);
		}
		if (a->color_mode != 0) {
			put_ustr(b, "_ColorMode", 10);
			put_float(b, (gfloat)a->color_mode);
		}
		put(b, 1, 4, FALSE);                  /* m_Colors: _Color */
		put_ustr(b, "_Color", 6);
		for (i = 0; i < 4; i++)
			put_float(b, a->v[i]);
		break;
	}
	case LF_TEST_DFMOD_MESH_COLLIDER:
		g_byte_array_set_size(b, 0);
		put_pptr(b, a->owner);
		put_pptr(b, 0);
		put(b, 0, 1, FALSE);
		put(b, a->inactive ? 0 : 1, 1, FALSE);
		put(b, 0, 1, FALSE);
		align(b, 4);
		put(b, 30, 4, FALSE);
		put_pptr(b, a->refs[0]);
		break;
	case LF_TEST_DFMOD_BOX_COLLIDER:
		g_byte_array_set_size(b, 0);
		put_pptr(b, a->owner);
		put_pptr(b, 0);
		put(b, a->trigger ? 1 : 0, 1, FALSE);
		put(b, a->inactive ? 0 : 1, 1, FALSE);
		align(b, 4);
		for (i = 0; i < 3; i++)
			put_float(b, a->v[3 + i]);        /* m_Size */
		for (i = 0; i < 3; i++)
			put_float(b, a->v[i]);            /* m_Center */
		break;
	case LF_TEST_DFMOD_SPHERE_COLLIDER:
	case LF_TEST_DFMOD_CAPSULE_COLLIDER:
		g_byte_array_set_size(b, 0);
		put_pptr(b, a->owner);
		put_pptr(b, 0);
		put(b, 0, 1, FALSE);
		put(b, a->inactive ? 0 : 1, 1, FALSE);
		align(b, 4);
		put_float(b, a->v[3]);                /* m_Radius */
		if (a->kind == LF_TEST_DFMOD_CAPSULE_COLLIDER) {
			put_float(b, a->v[4]);            /* m_Height */
			put(b, (guint64)(guint32)a->format, 4, FALSE);
		}
		for (i = 0; i < 3; i++)
			put_float(b, a->v[i]);            /* m_Center */
		break;
	case LF_TEST_DFMOD_PARTICLE_SYSTEM:
		g_byte_array_set_size(b, 0);
		put_pptr(b, a->owner);
		particle_object(a->particles, b);
		break;
	case LF_TEST_DFMOD_PARTICLE_RENDERER:
		g_byte_array_set_size(b, 0);
		put_pptr(b, a->owner);
		put(b, a->inactive ? 0 : 1, 1, FALSE);
		align(b, 4);
		put(b, a->n_refs, 4, FALSE);
		for (i = 0; i < a->n_refs; i++)
			put_pptr(b, a->refs[i]);
		put(b, (guint64)(guint32)a->format, 2, FALSE);
		align(b, 4);
		break;
	case LF_TEST_DFMOD_CUSTOM_DOOR:
		g_byte_array_set_size(b, 0);
		put_pptr(b, a->owner);
		put(b, 1, 1, FALSE);
		align(b, 4);
		put_pptr(b, a->refs[0]);
		put_ustr(b, "", 0);
		put(b, (guint64)(guint32)(gint)a->v[0], 4, FALSE);
		put(b, (guint64)(guint32)(gint)a->v[1], 4, FALSE);
		put(b, a->v[2] != 0.0f ? 1 : 0, 1, FALSE);
		align(b, 4);
		put_pptr(b, a->refs[1]);
		break;
	case LF_TEST_DFMOD_BEHAVIOUR:
		g_byte_array_set_size(b, 0);
		put_pptr(b, a->owner);
		put(b, 1, 1, FALSE);
		align(b, 4);
		put_pptr(b, a->refs[0]);
		put_ustr(b, "", 0);
		put(b, 0, 1, FALSE);
		align(b, 4);
		put(b, a->n_runtime, 4, FALSE);
		for (i = 0; i < a->n_runtime; i++) {
			put(b, (guint64)(guint32)a->runtime[i * 4 + 0], 4, FALSE);
			put(b, (guint64)(guint32)a->runtime[i * 4 + 1], 4, FALSE);
			put(b, (guint64)(guint32)a->runtime[i * 4 + 2], 4, FALSE);
			put(b, (guint64)(a->runtime[i * 4 + 3] != 0), 1, FALSE);
			align(b, 4);
		}
		put(b, 0, 1, FALSE);
		align(b, 4);
		break;
	default:
		break;
	}
}

/* a Mesh: submeshes, the index buffer and the vertex data (position,
 * normal and uv0 channels as floats in one stream) */
static void
mesh_object(const LfTestDfmodAsset *a, GByteArray *b)
{
	guint width;
	guint stride;
	guint first;
	guint i;
	guint k;

	width = a->wide ? 4 : 2;
	put(b, a->n_submeshes, 4, FALSE);
	first = 0;
	for (i = 0; i < a->n_submeshes; i++) {
		put(b, (guint64)first * width, 4, FALSE);
		put(b, a->submesh_counts[i], 4, FALSE);
		put(b, 0, 4, FALSE);                  /* triangles */
		put(b, 0, 4, FALSE);
		put(b, 0, 4, FALSE);
		put(b, a->n_vertices, 4, FALSE);
		first += a->submesh_counts[i];
	}
	put(b, 0, 1, FALSE);                      /* m_MeshCompression ... */
	put(b, 0, 1, FALSE);
	put(b, 1, 1, FALSE);
	put(b, 1, 1, FALSE);
	align(b, 4);
	put(b, a->wide ? 1 : 0, 4, FALSE);
	put(b, (guint64)first * width, 4, FALSE);
	for (i = 0; i < first; i++)
		put(b, a->indices[i], width, FALSE);
	align(b, 4);

	/* m_VertexData: 14 channels, stream 0 */
	put(b, a->vertex_count != 0 ? a->vertex_count : a->n_vertices, 4, FALSE);
	put(b, 14, 4, FALSE);
	stride = 12 + (a->normals != NULL ? 12 : 0) + (a->uvs != NULL ? 8 : 0);
	for (k = 0; k < 14; k++) {
		guint offset;
		guint dim;

		offset = 0;
		dim = 0;
		if (k == 0) {
			dim = a->n_vertices > 0 ? 3 : 0;
		} else if (k == 1 && a->normals != NULL) {
			offset = 12;
			dim = 3;
		} else if (k == 4 && a->uvs != NULL) {
			offset = a->normals != NULL ? 24 : 12;
			dim = 2;
		}
		put(b, 0, 1, FALSE);
		put(b, offset, 1, FALSE);
		put(b, 0, 1, FALSE);                  /* float */
		put(b, dim, 1, FALSE);
	}
	put(b, (guint64)a->n_vertices * stride, 4, FALSE);
	for (i = 0; i < a->n_vertices; i++) {
		for (k = 0; k < 3; k++)
			put_float(b, a->positions[i * 3 + k]);
		for (k = 0; a->normals != NULL && k < 3; k++)
			put_float(b, a->normals[i * 3 + k]);
		for (k = 0; a->uvs != NULL && k < 2; k++)
			put_float(b, a->uvs[i * 2 + k]);
	}
	align(b, 4);
	put(b, 0, 4, FALSE);                      /* m_StreamData: none */
	put(b, 0, 4, FALSE);
	put_ustr(b, "", 0);
}

static GByteArray *
object_bytes(const LfTestDfmodAsset *a, GByteArray *ress, GByteArray *resource)
{
	GByteArray *b;
	const guint8 *data;
	gsize n;
	gchar *path;

	b = g_byte_array_new();
	data = a->data != NULL ? (const guint8 *)g_bytes_get_data(a->data, &n) : NULL;
	if (data == NULL)
		n = 0;
	put_ustr(b, a->name, strlen(a->name));

	switch (a->kind) {
	case LF_TEST_DFMOD_TEXTURE:
		put(b, 0, 4, FALSE);                  /* m_ForcedFallbackFormat */
		put(b, 0, 1, FALSE);
		align(b, 4);
		put(b, a->width, 4, FALSE);
		put(b, a->height, 4, FALSE);
		put(b, (guint64)n, 4, FALSE);
		put(b, (guint64)(guint32)a->format, 4, FALSE);
		put(b, 1, 4, FALSE);                  /* m_MipCount */
		put(b, 0, 1, FALSE);
		put(b, 0, 1, FALSE);
		align(b, 4);
		put(b, 1, 4, FALSE);                  /* m_ImageCount */
		put(b, 2, 4, FALSE);                  /* m_TextureDimension */
		put(b, 0, 4, FALSE);
		put(b, 1, 4, FALSE);
		put(b, 0, 4, FALSE);                  /* m_MipBias 0.0f */
		put(b, 1, 4, FALSE);
		put(b, 0, 4, FALSE);
		put(b, 1, 4, FALSE);
		if (a->streamed) {
			put(b, 0, 4, FALSE);              /* empty image data */
			align(b, 4);
			put(b, ress->len, 4, FALSE);
			put(b, (guint64)n, 4, FALSE);
			g_byte_array_append(ress, data, (guint)n);
			align(ress, 16);
			path = g_strdup_printf("archive:/%s/%s.resS", CAB, CAB);
			put_ustr(b, path, strlen(path));
			g_free(path);
		} else {
			put(b, (guint64)n, 4, FALSE);
			g_byte_array_append(b, data, (guint)n);
			align(b, 4);
			put(b, 0, 4, FALSE);
			put(b, 0, 4, FALSE);
			put_ustr(b, "", 0);
		}
		break;
	case LF_TEST_DFMOD_TEXTURE_ARRAY:
		put(b, 1, 4, FALSE);                  /* m_ColorSpace */
		put(b, (guint64)(guint32)a->format, 4, FALSE);
		put(b, a->width, 4, FALSE);
		put(b, a->height, 4, FALSE);
		put(b, a->depth, 4, FALSE);
		put(b, 1, 4, FALSE);                  /* m_MipCount */
		put(b, (guint64)n, 4, FALSE);         /* m_DataSize */
		put(b, 0, 4, FALSE);
		put(b, 1, 4, FALSE);
		put(b, 0, 4, FALSE);
		put(b, 1, 4, FALSE);
		put(b, 0, 4, FALSE);                  /* m_UsageMode */
		put(b, 0, 1, FALSE);
		align(b, 4);
		put(b, (guint64)n, 4, FALSE);
		g_byte_array_append(b, data, (guint)n);
		align(b, 4);
		put(b, 0, 4, FALSE);
		put(b, 0, 4, FALSE);
		put_ustr(b, "", 0);
		break;
	case LF_TEST_DFMOD_TEXT:
		put_ustr(b, (const gchar *)data, n);
		break;
	case LF_TEST_DFMOD_AUDIO:
		put(b, 1, 4, FALSE);                  /* m_LoadType */
		put(b, 1, 4, FALSE);
		put(b, 22050, 4, FALSE);
		put(b, 16, 4, FALSE);
		put(b, 0, 4, FALSE);                  /* m_Length */
		put(b, 0, 1, FALSE);
		put(b, 0, 1, FALSE);
		align(b, 4);
		put(b, 0, 4, FALSE);
		put(b, 1, 1, FALSE);
		put(b, 0, 1, FALSE);
		put(b, 1, 1, FALSE);
		align(b, 4);
		path = g_strdup_printf("archive:/%s/%s.resource", CAB, CAB);
		put_ustr(b, path, strlen(path));
		g_free(path);
		put(b, resource->len, 8, FALSE);
		put(b, (guint64)n, 8, FALSE);
		put(b, 0, 4, FALSE);
		g_byte_array_append(resource, data, (guint)n);
		align(resource, 32);
		break;
	case LF_TEST_DFMOD_SCRIPT:
		put(b, 0, 4, FALSE);
		put_ustr(b, a->name, strlen(a->name));
		break;
	case LF_TEST_DFMOD_MESH:
		mesh_object(a, b);
		break;
	default:
		prefab_object(a, b);
		break;
	}
	return b;
}

/* the AssetBundle object: m_Container lists every asset with a path */
static GByteArray *
bundle_object(const LfTestDfmodAsset *assets, guint n)
{
	GByteArray *b;
	guint count;
	guint i;

	b = g_byte_array_new();
	put_ustr(b, "testmod.dfmod", 13);
	put(b, 0, 4, FALSE);                      /* m_PreloadTable: empty */
	count = 0;
	for (i = 0; i < n; i++) {
		if (assets[i].container != NULL)
			count++;
	}
	put(b, count, 4, FALSE);
	for (i = 0; i < n; i++) {
		if (assets[i].container == NULL)
			continue;
		put_ustr(b, assets[i].container, strlen(assets[i].container));
		put(b, 0, 4, FALSE);
		put(b, 0, 4, FALSE);
		put(b, 0, 4, FALSE);                  /* m_FileID */
		put(b, (guint64)(i + 2), 8, FALSE);   /* path ids: 1 is the bundle */
	}
	put(b, 1, 4, FALSE);
	put_ustr(b, "testmod.dfmod", 13);
	put(b, 0, 1, FALSE);
	align(b, 4);
	return b;
}

/* the serialized file node */
static GBytes *
serialized_file(const LfTestDfmodOptions *o, const LfTestDfmodAsset *assets, guint n,
                GByteArray *ress, GByteArray *resource)
{
	GByteArray *meta;
	GByteArray *file;
	GPtrArray *objects;
	guint32 version;
	guint header_size;
	guint32 data_offset;
	GArray *starts;
	GByteArray *data;
	guint i;

	version = o->sf_version != 0 ? o->sf_version : 21;
	header_size = version >= 22 ? 48 : 20;

	objects = g_ptr_array_new_with_free_func((GDestroyNotify)g_byte_array_unref);
	g_ptr_array_add(objects, bundle_object(assets, n));
	for (i = 0; i < n; i++)
		g_ptr_array_add(objects, object_bytes(&assets[i], ress, resource));

	/* object data, each aligned to 8 */
	data = g_byte_array_new();
	starts = g_array_new(FALSE, FALSE, sizeof(guint32));
	for (i = 0; i < objects->len; i++) {
		GByteArray *ob;
		guint32 at;

		align(data, 8);
		at = data->len;
		g_array_append_val(starts, at);
		ob = (GByteArray *)g_ptr_array_index(objects, i);
		g_byte_array_append(data, ob->data, ob->len);
	}

	/* metadata */
	meta = g_byte_array_new();
	put_cstr(meta, "2019.4.10f1");
	put(meta, 19, 4, FALSE);
	put(meta, o->no_type_trees ? 0 : 1, 1, FALSE);
	put(meta, G_N_ELEMENTS(class_ids), 4, FALSE);
	for (i = 0; i < G_N_ELEMENTS(class_ids); i++) {
		static const guint8 hash[16] = { 0 };

		gboolean behaviour;

		behaviour = class_ids[i] == 114 || class_ids[i] == CUSTOM_DOOR_TYPE;
		put(meta, behaviour ? 114u : (guint32)class_ids[i], 4, FALSE);
		if (version >= 16)
			put(meta, 0, 1, FALSE);
		if (version >= 17)
			put(meta, behaviour ? 0 : 0xffff, 2, FALSE);
		/* a MonoBehaviour carries its script's hash first */
		if (behaviour)
			g_byte_array_append(meta, hash, 16);
		g_byte_array_append(meta, hash, 16);
		if (!o->no_type_trees) {
			write_tree(class_ids[i], version, meta);
			if (version >= 21)
				put(meta, 0, 4, FALSE);
		}
	}
	put(meta, objects->len, 4, FALSE);
	for (i = 0; i < objects->len; i++) {
		gint32 cls;

		/* alignment counts from the file start: the header comes first */
		while ((header_size + meta->len) % 4 != 0)
			put(meta, 0, 1, FALSE);
		cls = i == 0 ? 142 : class_of(assets[i - 1].kind);
		put(meta, i + 1, 8, FALSE);
		put(meta, g_array_index(starts, guint32, i), version >= 22 ? 8 : 4, FALSE);
		put(meta, ((GByteArray *)g_ptr_array_index(objects, i))->len, 4, FALSE);
		put(meta, type_index_of(cls), 4, FALSE);
	}
	put(meta, 0, 4, FALSE);                   /* script types */
	put(meta, 0, 4, FALSE);                   /* externals */
	if (version >= 20)
		put(meta, 0, 4, FALSE);               /* ref types */
	put_cstr(meta, "");

	data_offset = (guint32)((header_size + meta->len + 15) & ~15u);

	file = g_byte_array_new();
	if (version >= 22) {
		put(file, 0, 4, TRUE);
		put(file, 0, 4, TRUE);
		put(file, version, 4, TRUE);
		put(file, 0, 4, TRUE);
		put(file, 0, 4, TRUE);                /* little endian + reserved */
		put(file, meta->len, 4, TRUE);
		put(file, data_offset + data->len, 8, TRUE);
		put(file, data_offset, 8, TRUE);
		put(file, 0, 8, TRUE);
	} else {
		put(file, meta->len, 4, TRUE);
		put(file, data_offset + data->len, 4, TRUE);
		put(file, version, 4, TRUE);
		put(file, data_offset, 4, TRUE);
		put(file, 0, 4, TRUE);
	}
	g_byte_array_append(file, meta->data, meta->len);
	while (file->len < data_offset)
		put(file, 0, 1, FALSE);
	g_byte_array_append(file, data->data, data->len);

	g_byte_array_unref(meta);
	g_byte_array_unref(data);
	g_array_unref(starts);
	g_ptr_array_unref(objects);
	return g_byte_array_free_to_bytes(file);
}

/* ------------------------------------------------------------------ */
/* compression                                                        */
/* ------------------------------------------------------------------ */

#ifndef LF_HAS_LZ4
/* an LZ4 block holding one literal run: valid for any decoder */
static GByteArray *
lz4_literals(const guint8 *src, gsize n)
{
	GByteArray *b;
	gsize rest;

	b = g_byte_array_new();
	if (n >= 15) {
		put(b, 0xf0, 1, FALSE);
		rest = n - 15;
		while (rest >= 255) {
			put(b, 255, 1, FALSE);
			rest -= 255;
		}
		put(b, rest, 1, FALSE);
	} else {
		put(b, (guint64)(n << 4), 1, FALSE);
	}
	g_byte_array_append(b, src, (guint)n);
	return b;
}
#endif

static GByteArray *
compress(guint method, const guint8 *src, gsize n)
{
	GByteArray *b;

	switch (method) {
	case LF_UNITY_COMPRESSION_LZ4:
	case LF_UNITY_COMPRESSION_LZ4HC: {
#ifdef LF_HAS_LZ4
		int bound;
		int got;

		bound = LZ4_compressBound((int)n);
		b = g_byte_array_sized_new((guint)bound);
		g_byte_array_set_size(b, (guint)bound);
		if (method == LF_UNITY_COMPRESSION_LZ4HC)
			got = LZ4_compress_HC((const char *)src, (char *)b->data, (int)n, bound, 9);
		else
			got = LZ4_compress_default((const char *)src, (char *)b->data, (int)n, bound);
		g_assert_cmpint(got, >, 0);
		g_byte_array_set_size(b, (guint)got);
		return b;
#else
		return lz4_literals(src, n);
#endif
	}
	case LF_UNITY_COMPRESSION_LZMA: {
#ifdef LF_HAS_LZMA
		lzma_stream s = LZMA_STREAM_INIT;
		lzma_options_lzma opt;
		guint8 *out;
		gsize cap;
		lzma_ret ret;

		g_assert_true(lzma_lzma_preset(&opt, 6) == 0);
		opt.dict_size = 1 << 16;
		g_assert_cmpint(lzma_alone_encoder(&s, &opt), ==, LZMA_OK);
		cap = n + n / 2 + 1024;
		out = (guint8 *)g_malloc(cap);
		s.next_in = src;
		s.avail_in = n;
		s.next_out = out;
		s.avail_out = cap;
		do {
			ret = lzma_code(&s, LZMA_FINISH);
		} while (ret == LZMA_OK);
		g_assert_cmpint(ret, ==, LZMA_STREAM_END);
		/* Unity drops the alone format's 8-byte size field */
		b = g_byte_array_new();
		g_byte_array_append(b, out, 5);
		g_byte_array_append(b, out + 13, (guint)(cap - s.avail_out - 13));
		lzma_end(&s);
		g_free(out);
		return b;
#else
		g_error("the LZMA fixture needs liblzma");
		return NULL;
#endif
	}
	default:
		b = g_byte_array_new();
		g_byte_array_append(b, src, (guint)n);
		return b;
	}
}

/* ------------------------------------------------------------------ */
/* the bundle                                                         */
/* ------------------------------------------------------------------ */

GBytes *
lf_test_dfmod_build(const LfTestDfmodOptions *options, const LfTestDfmodAsset *assets,
                    guint n_assets)
{
	LfTestDfmodOptions o;
	GByteArray *ress;
	GByteArray *resource;
	GBytes *cab;
	GByteArray *stream;
	GByteArray *info;
	GByteArray *blocks;
	GByteArray *stored_info;
	GByteArray *out;
	GArray *sizes;
	gsize block_size;
	gsize at;
	guint n_blocks;
	guint32 flags;
	gchar *name;
	guint i;
	guint64 offsets[3];
	guint64 lengths[3];
	guint n_nodes;

	memset(&o, 0, sizeof(o));
	if (options != NULL)
		o = *options;

	ress = g_byte_array_new();
	resource = g_byte_array_new();
	cab = serialized_file(&o, assets, n_assets, ress, resource);

	/* the uncompressed stream: the CAB, then .resS, then .resource */
	stream = g_byte_array_new();
	g_byte_array_append(stream, g_bytes_get_data(cab, NULL), (guint)g_bytes_get_size(cab));
	offsets[0] = 0;
	lengths[0] = g_bytes_get_size(cab);
	n_nodes = 1;
	if (ress->len > 0) {
		offsets[n_nodes] = stream->len;
		lengths[n_nodes] = ress->len;
		g_byte_array_append(stream, ress->data, ress->len);
		n_nodes++;
	}
	if (resource->len > 0) {
		offsets[n_nodes] = stream->len;
		lengths[n_nodes] = resource->len;
		g_byte_array_append(stream, resource->data, resource->len);
		n_nodes++;
	}

	/* blocks */
	block_size = o.block_size != 0 ? o.block_size : stream->len;
	blocks = g_byte_array_new();
	sizes = g_array_new(FALSE, FALSE, sizeof(guint32));
	n_blocks = 0;
	for (at = 0; at < stream->len; at += block_size) {
		gsize len;
		GByteArray *c;
		guint32 v;

		len = MIN(block_size, stream->len - at);
		c = compress(o.compression, stream->data + at, len);
		v = (guint32)len;
		g_array_append_val(sizes, v);
		v = c->len;
		g_array_append_val(sizes, v);
		g_byte_array_append(blocks, c->data, c->len);
		g_byte_array_unref(c);
		n_blocks++;
	}

	/* blocks info */
	info = g_byte_array_new();
	for (i = 0; i < 16; i++)
		put(info, 0, 1, TRUE);
	put(info, n_blocks, 4, TRUE);
	for (i = 0; i < n_blocks; i++) {
		put(info, g_array_index(sizes, guint32, i * 2), 4, TRUE);
		put(info, g_array_index(sizes, guint32, i * 2 + 1), 4, TRUE);
		put(info, o.compression | 0x40, 2, TRUE);
	}
	put(info, n_nodes, 4, TRUE);
	for (i = 0; i < n_nodes; i++) {
		put(info, offsets[i], 8, TRUE);
		put(info, lengths[i], 8, TRUE);
		put(info, i == 0 ? 4 : 0, 4, TRUE);
		name = i == 0 ? g_strdup(CAB) :
		       g_strdup_printf("%s.%s", CAB, (i == 1 && ress->len > 0) ? "resS" : "resource");
		put_cstr(info, name);
		g_free(name);
	}
	stored_info = compress(o.info_compression, info->data, info->len);

	/* the file */
	flags = o.info_compression | 0x40 | 0x200 | (o.info_at_end ? 0x80 : 0);
	out = g_byte_array_new();
	put_cstr(out, "UnityFS");
	put(out, 7, 4, TRUE);
	put_cstr(out, "5.x.x");
	put_cstr(out, "2019.4.10f1");
	put(out, 0, 8, TRUE);                     /* size, patched below */
	put(out, stored_info->len, 4, TRUE);
	put(out, info->len, 4, TRUE);
	put(out, flags, 4, TRUE);
	align(out, 16);
	if (!o.info_at_end)
		g_byte_array_append(out, stored_info->data, stored_info->len);
	align(out, 16);
	g_byte_array_append(out, blocks->data, blocks->len);
	if (o.info_at_end)
		g_byte_array_append(out, stored_info->data, stored_info->len);
	{
		guint64 total;
		guint k;
		gsize size_at;

		/* "UnityFS\0" + version + "5.x.x\0" + "2019.4.10f1\0" */
		size_at = 8 + 4 + 6 + 12;
		total = out->len;
		for (k = 0; k < 8; k++)
			out->data[size_at + k] = (guint8)((total >> (8 * (7 - k))) & 0xff);
	}

	g_bytes_unref(cab);
	g_byte_array_unref(ress);
	g_byte_array_unref(resource);
	g_byte_array_unref(stream);
	g_byte_array_unref(info);
	g_byte_array_unref(stored_info);
	g_byte_array_unref(blocks);
	g_array_unref(sizes);
	return g_byte_array_free_to_bytes(out);
}

void
lf_test_dfmod_write(const gchar *path, const LfTestDfmodOptions *options,
                    const LfTestDfmodAsset *assets, guint n_assets)
{
	GBytes *b;
	GError *error;

	b = lf_test_dfmod_build(options, assets, n_assets);
	error = NULL;
	g_file_set_contents(path, g_bytes_get_data(b, NULL), (gssize)g_bytes_get_size(b), &error);
	g_assert_no_error(error);
	g_bytes_unref(b);
}

GBytes *
lf_test_fsb5(guint32 codec, guint channels, guint rate_index, const guint8 *data, gsize length)
{
	GByteArray *b;
	guint64 field;
	guint i;

	b = g_byte_array_new();
	g_byte_array_append(b, (const guint8 *)"FSB5", 4);
	put(b, 1, 4, FALSE);
	put(b, 1, 4, FALSE);                      /* one sample */
	put(b, 8, 4, FALSE);                      /* its header */
	put(b, 0, 4, FALSE);                      /* no names */
	put(b, length, 4, FALSE);
	put(b, codec, 4, FALSE);
	for (i = 0; i < 32; i++)                  /* zero, hash, dummy */
		put(b, 0, 1, FALSE);
	field = ((guint64)rate_index << 1) | ((guint64)(channels == 2 ? 1 : 0) << 5) |
	        ((guint64)(length / (channels * 2)) << 34);
	put(b, field, 8, FALSE);
	g_byte_array_append(b, data, (guint)length);
	return g_byte_array_free_to_bytes(b);
}

/*
 * The standard mod's pixels:
 *   TEXTURE.210_3-0, RGBA32 4x2, stored bottom row first: the bottom row
 *     is red (255,0,0,255) x4, the top row green (0,255,0,128) x4, so the
 *     decoded image's first row is green.
 *   TEXTURE.302_1-0, DXT1 8x4, two blocks: the left block solid blue
 *     (c0 = c1 = 0x001f), the right block solid white (0xffff).
 */
GBytes *
lf_test_dfmod_standard(const LfTestDfmodOptions *options)
{
	static const gchar manifest[] =
		"{ \"ModTitle\": \"Test Mod\", \"ModVersion\": \"1.2\", "
		"\"ModAuthor\": \"librefall tests\", \"ContactInfo\": \"\", "
		"\"DFUnity_Version\": \"0.10.25\", \"ModDescription\": \"A synthetic bundle\", "
		"\"GUID\": \"00000000-1111-2222-3333-444444444444\", "
		"\"Dependencies\": [ { \"Name\": \"base-pack\", \"IsOptional\": false } ] }";
	static const gchar world[] = "{ \"Name\": \"Test Location\", \"MapId\": 1 }";
	static const gchar csv[] = "Key,Value\ntest,ok\n";
	guint8 rgba[4 * 2 * 4];
	guint8 dxt[16];
	gint16 pcm[64];
	LfTestDfmodAsset a[10];
	GBytes *owned[6];
	GBytes *out;
	guint i;

	for (i = 0; i < 4; i++) {
		rgba[i * 4 + 0] = 255; rgba[i * 4 + 1] = 0; rgba[i * 4 + 2] = 0; rgba[i * 4 + 3] = 255;
		rgba[16 + i * 4 + 0] = 0; rgba[16 + i * 4 + 1] = 255; rgba[16 + i * 4 + 2] = 0;
		rgba[16 + i * 4 + 3] = 128;
	}
	memset(dxt, 0, sizeof(dxt));
	dxt[0] = 0x1f; dxt[2] = 0x1f;             /* blue, indices 0 */
	dxt[8] = 0xff; dxt[9] = 0xff; dxt[10] = 0xff; dxt[11] = 0xff;
	for (i = 0; i < G_N_ELEMENTS(pcm); i++)
		pcm[i] = (gint16)(i * 100);

	owned[0] = g_bytes_new_static(manifest, sizeof(manifest) - 1);
	owned[1] = g_bytes_new(rgba, sizeof(rgba));
	owned[2] = g_bytes_new(dxt, sizeof(dxt));
	owned[3] = g_bytes_new_static(world, sizeof(world) - 1);
	owned[4] = lf_test_fsb5(2, 1, 5, (const guint8 *)pcm, sizeof(pcm));
	owned[5] = lf_test_fsb5(15, 2, 8, (const guint8 *)pcm, sizeof(pcm));

	memset(a, 0, sizeof(a));
	a[0].kind = LF_TEST_DFMOD_TEXT;
	a[0].name = "testmod.dfmod";
	a[0].container = "assets/game/mods/testmod/testmod.dfmod.json";
	a[0].data = owned[0];
	a[1].kind = LF_TEST_DFMOD_TEXTURE;
	a[1].name = "TEXTURE.210_3-0";
	a[1].container = "assets/game/mods/testmod/textures/texture.210_3-0.png";
	a[1].format = 4;
	a[1].width = 4;
	a[1].height = 2;
	a[1].data = owned[1];
	a[2].kind = LF_TEST_DFMOD_TEXTURE;
	a[2].name = "TEXTURE.302_1-0";
	a[2].container = "assets/game/mods/testmod/textures/texture.302_1-0.png";
	a[2].format = 10;
	a[2].width = 8;
	a[2].height = 4;
	a[2].streamed = TRUE;
	a[2].data = owned[2];
	a[3].kind = LF_TEST_DFMOD_TEXT;
	a[3].name = "location-1";
	a[3].container = "assets/game/mods/testmod/worlddata/location-1.json";
	a[3].data = owned[3];
	a[4].kind = LF_TEST_DFMOD_TEXT;
	a[4].name = "strings";
	a[4].container = "assets/game/mods/testmod/misc/strings.csv";
	a[4].data = g_bytes_new_static(csv, sizeof(csv) - 1);
	a[5].kind = LF_TEST_DFMOD_AUDIO;
	a[5].name = "WATER";
	a[5].container = "assets/game/mods/testmod/sound/water.wav";
	a[5].data = owned[4];
	a[6].kind = LF_TEST_DFMOD_AUDIO;
	a[6].name = "MUSIC";
	a[6].container = "assets/game/mods/testmod/sound/music.ogg";
	a[6].data = owned[5];
	a[7].kind = LF_TEST_DFMOD_SCRIPT;
	a[7].name = "TestModLoader";
	a[8].kind = LF_TEST_DFMOD_MESH;
	a[8].name = "Barrel";
	a[8].container = "assets/game/mods/testmod/models/barrel.prefab";

	out = lf_test_dfmod_build(options, a, 9);
	g_bytes_unref(a[4].data);
	for (i = 0; i < G_N_ELEMENTS(owned); i++)
		g_bytes_unref(owned[i]);
	return out;
}
