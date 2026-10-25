/*
 * lf-unity-private.h - private pieces of the UnityFS / .dfmod reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not scanned.  The public surface is LfUnityBundle
 * (formats/lf-unity-bundle.h) and LfDfmod (mod/lf-dfmod.h); this header
 * holds what they share and what the tests poke at directly:
 *
 * - block decompression (LZ4 / LZ4HC through liblz4, LZMA through xz's
 *   liblzma, both optional at build time);
 * - an endian-aware bounds-checked reader;
 * - the serialized file ("CAB-..." node): types with their type trees,
 *   the object table, and a type-tree driven value reader;
 * - Texture2D pixel decoding (RGBA32, ARGB32, BGRA32, RGB24, Alpha8,
 *   RGB565, ARGB4444, RGBA4444, DXT1, DXT5);
 * - Mesh decoding (vertex channels and streams, 16 / 32-bit index
 *   buffers, submeshes) for the prefabs of mod bundles;
 * - FSB5 sound banks (AudioClip resources) to WAV / MP3.
 *
 * Everything here works from public format descriptions of Unity's
 * files; no Unity or FMOD code is used.
 */

#ifndef LF_UNITY_PRIVATE_H
#define LF_UNITY_PRIVATE_H

#include <glib.h>

G_BEGIN_DECLS

/* ------------------------------------------------------------------ */
/* compression                                                        */
/* ------------------------------------------------------------------ */

/* the low six bits of UnityFS block and blocks-info flags */
#define LF_UNITY_COMPRESSION_NONE  (0)
#define LF_UNITY_COMPRESSION_LZMA  (1)
#define LF_UNITY_COMPRESSION_LZ4   (2)
#define LF_UNITY_COMPRESSION_LZ4HC (3)

/*
 * lf_unity_decompress:
 * Decompresses @src_length bytes of @src (compression @method) into
 * exactly @dst_length bytes.  Returns NULL with LF_ERROR_UNSUPPORTED for
 * an unknown method or one this build lacks, LF_ERROR_INVALID_DATA when
 * the stream is corrupt or does not produce @dst_length bytes.
 */
GBytes *
lf_unity_decompress(
	guint          method,
	const guint8  *src,
	gsize          src_length,
	gsize          dst_length,
	GError       **error
);

/* whether this build can decompress @method */
gboolean
lf_unity_compression_available(guint method);

/* a short name ("none", "lzma", "lz4", "lz4hc", "unknown") */
const gchar *
lf_unity_compression_name(guint method);

/* ------------------------------------------------------------------ */
/* reader                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
	const guint8 *data;
	gsize         length;
	gsize         pos;
	gboolean      big_endian;
	gboolean      failed;   /* sticky: any short read */
	GBytes       *owner;    /* optional: @data lies in it at owner_offset, */
	gsize         owner_offset; /* so byte runs become zero-copy slices */
} LfUnityReader;

void     lf_unity_reader_init(LfUnityReader *r, const guint8 *data, gsize length, gboolean big_endian);
gboolean lf_unity_reader_seek(LfUnityReader *r, gsize pos);
gboolean lf_unity_reader_skip(LfUnityReader *r, gsize count);
void     lf_unity_reader_align(LfUnityReader *r, gsize alignment);
guint8   lf_unity_reader_u8(LfUnityReader *r);
guint16  lf_unity_reader_u16(LfUnityReader *r);
guint32  lf_unity_reader_u32(LfUnityReader *r);
guint64  lf_unity_reader_u64(LfUnityReader *r);
const guint8 *lf_unity_reader_bytes(LfUnityReader *r, gsize count);
/* a NUL-terminated string (a fresh copy), or NULL and failed */
gchar   *lf_unity_reader_cstring(LfUnityReader *r);

/* ------------------------------------------------------------------ */
/* type trees and values                                              */
/* ------------------------------------------------------------------ */

/* TypeTreeNode.m_MetaFlag: align the stream to 4 after this field */
#define LF_UNITY_META_ALIGN (0x4000)

/* the type string offsets with this bit set index the common strings */
#define LF_UNITY_COMMON_STRING_BIT (0x80000000u)

/*
 * lf_unity_common_string:
 * Unity's built-in type tree string table (the strings every type tree
 * may refer to by offset instead of storing them).  Returns NULL for an
 * offset that does not start a known string.
 */
const gchar *
lf_unity_common_string(guint32 offset);

/* the offset of @name in the common table, or -1 (for the fixtures) */
gint
lf_unity_common_string_offset(const gchar *name);

typedef struct {
	const gchar *type;       /* owned by the tree's string chunk or static */
	const gchar *name;
	gint         level;
	guint8       type_flags; /* bit 0: is an array */
	gint32       byte_size;
	guint32      meta_flag;
} LfUnityTypeNode;

typedef struct {
	gint32           class_id;
	gint16           script_index;
	LfUnityTypeNode *nodes;    /* NULL when the file has no type trees */
	guint            n_nodes;
	GStringChunk    *strings;
} LfUnityType;

typedef enum {
	LF_UNITY_VALUE_INT,
	LF_UNITY_VALUE_FLOAT,
	LF_UNITY_VALUE_BYTES,   /* string, TypelessData, arrays of 1-byte leaves */
	LF_UNITY_VALUE_ARRAY,
	LF_UNITY_VALUE_STRUCT
} LfUnityValueKind;

typedef struct _LfUnityValue LfUnityValue;

struct _LfUnityValue {
	LfUnityValueKind  kind;
	const gchar      *name;     /* field name; borrowed from the type */
	const gchar      *type;     /* type name; borrowed from the type */
	gint64            i;        /* INT (unsigned values are stored bit-cast) */
	gdouble           f;        /* FLOAT */
	GBytes           *bytes;    /* BYTES */
	GPtrArray        *children; /* ARRAY elements / STRUCT fields (LfUnityValue*) */
};

void lf_unity_value_free(LfUnityValue *value);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfUnityValue, lf_unity_value_free)

/*
 * lf_unity_value_get:
 * Looks up a '/'-separated field path inside STRUCT values, e.g.
 * "m_StreamData/offset".  Returns NULL when a step is missing.
 */
LfUnityValue *
lf_unity_value_get(
	LfUnityValue *value,
	const gchar  *path
);

/* the INT at @path (FLOAT values are truncated), or @fallback */
gint64
lf_unity_value_get_int(
	LfUnityValue *value,
	const gchar  *path,
	gint64        fallback
);

/* the BYTES at @path (transfer none), or NULL */
GBytes *
lf_unity_value_get_bytes(
	LfUnityValue *value,
	const gchar  *path
);

/* the BYTES at @path as a NUL-terminated copy, or NULL */
gchar *
lf_unity_value_dup_string(
	LfUnityValue *value,
	const gchar  *path
);

/* ------------------------------------------------------------------ */
/* serialized files                                                   */
/* ------------------------------------------------------------------ */

typedef struct {
	gint64  path_id;
	guint64 offset;      /* absolute inside the file (data offset + start) */
	guint32 size;
	gint32  class_id;
	gint    type_index;  /* into types, -1 when unknown */
} LfUnityObject;

typedef struct {
	GBytes        *data;
	guint32        version;
	gboolean       big_endian;
	gchar         *unity_version;
	gint32         platform;
	gboolean       has_type_trees;
	GArray        *types;     /* LfUnityType */
	GArray        *objects;   /* LfUnityObject */
	GPtrArray     *externals; /* gchar* path names */
	GHashTable    *by_path;   /* path id -> index + 1 into objects */
} LfUnityAssetFile;

/*
 * lf_unity_asset_file_new:
 * Parses a serialized file's header, metadata, types (with their type
 * trees) and object table.  Versions 14 .. 22 are read (Unity 5.5 to
 * 2022); others fail with LF_ERROR_UNKNOWN_VERSION.  Truncated or
 * inconsistent data fails with LF_ERROR_INVALID_DATA.  Keeps a
 * reference to @data.
 */
LfUnityAssetFile *
lf_unity_asset_file_new(
	GBytes  *data,
	GError **error
);

void lf_unity_asset_file_free(LfUnityAssetFile *file);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfUnityAssetFile, lf_unity_asset_file_free)

/* the object with @path_id, or NULL (a hash lookup) */
const LfUnityObject *
lf_unity_asset_file_find_object(
	const LfUnityAssetFile *file,
	gint64                  path_id
);

/*
 * lf_unity_asset_file_read_object:
 * Reads @object through its type tree into a STRUCT value.  Fails with
 * LF_ERROR_UNSUPPORTED when the file was built without type trees, and
 * LF_ERROR_INVALID_DATA when the object's bytes do not match its tree.
 */
LfUnityValue *
lf_unity_asset_file_read_object(
	const LfUnityAssetFile  *file,
	const LfUnityObject     *object,
	GError                 **error
);

/*
 * lf_unity_asset_file_peek_name:
 * The m_Name of a named object (the first field of every named Unity
 * object: a length-prefixed string), without needing a type tree.
 * Returns NULL when the object does not start with a plausible string.
 */
gchar *
lf_unity_asset_file_peek_name(
	const LfUnityAssetFile *file,
	const LfUnityObject    *object
);

/* the Unity class ids this reader decodes */
#define LF_UNITY_CLASS_GAME_OBJECT (1)
#define LF_UNITY_CLASS_TRANSFORM   (4)
#define LF_UNITY_CLASS_MATERIAL    (21)
#define LF_UNITY_CLASS_MESH_RENDERER (23)
#define LF_UNITY_CLASS_TEXTURE2D   (28)
#define LF_UNITY_CLASS_MESH_FILTER (33)
#define LF_UNITY_CLASS_MESH        (43)
#define LF_UNITY_CLASS_MESH_COLLIDER (64)
#define LF_UNITY_CLASS_BOX_COLLIDER (65)
#define LF_UNITY_CLASS_LIGHT       (108)
#define LF_UNITY_CLASS_SPHERE_COLLIDER (135)
#define LF_UNITY_CLASS_CAPSULE_COLLIDER (136)
#define LF_UNITY_CLASS_PARTICLE_SYSTEM (198)
#define LF_UNITY_CLASS_PARTICLE_SYSTEM_RENDERER (199)
#define LF_UNITY_CLASS_MONO_BEHAVIOUR (114)
#define LF_UNITY_CLASS_RECT_TRANSFORM (224)
#define LF_UNITY_CLASS_TEXT_ASSET  (49)
#define LF_UNITY_CLASS_AUDIO_CLIP  (83)
#define LF_UNITY_CLASS_MONO_SCRIPT (115)
#define LF_UNITY_CLASS_ASSET_BUNDLE (142)
#define LF_UNITY_CLASS_TEXTURE2D_ARRAY (187)  /* gaps G8 */

/* a class name for listings ("Texture2D", ..., or NULL when unknown) */
const gchar *
lf_unity_class_name(gint32 class_id);

/* ------------------------------------------------------------------ */
/* textures                                                           */
/* ------------------------------------------------------------------ */

/* TextureFormat values this reader decodes */
#define LF_UNITY_TEX_ALPHA8   (1)
#define LF_UNITY_TEX_ARGB4444 (2)
#define LF_UNITY_TEX_RGB24    (3)
#define LF_UNITY_TEX_RGBA32   (4)
#define LF_UNITY_TEX_ARGB32   (5)
#define LF_UNITY_TEX_RGB565   (7)
#define LF_UNITY_TEX_DXT1     (10)
#define LF_UNITY_TEX_DXT5     (12)
#define LF_UNITY_TEX_RGBA4444 (13)
#define LF_UNITY_TEX_BGRA32   (14)
#define LF_UNITY_TEX_BC7      (25)
#define LF_UNITY_TEX_DXT1_CRUNCHED (28)
#define LF_UNITY_TEX_DXT5_CRUNCHED (29)

/* a name for listings ("DXT5", "RGBA32", ... or NULL) */
const gchar *
lf_unity_texture_format_name(gint format);

/* the byte size of the top mip of @format at @width x @height, or 0 */
gsize
lf_unity_texture_level_size(
	gint  format,
	guint width,
	guint height
);

/*
 * lf_unity_texture_decode:
 * Decodes the top mip level of a Texture2D's pixel data to tightly
 * packed RGBA8, top row first (Unity stores rows bottom-up).  Fails with
 * LF_ERROR_UNSUPPORTED for other formats (crunched textures among them)
 * and LF_ERROR_INVALID_DATA when @data is shorter than the level.
 */
GBytes *
lf_unity_texture_decode(
	gint           format,
	guint          width,
	guint          height,
	const guint8  *data,
	gsize          length,
	GError       **error
);

/*
 * lf_dxt_decode:
 * DXT1 (BC1, with the three-colour transparent mode) and DXT5 (BC3)
 * block decoding into @rgba (@width x @height RGBA8, rows in block
 * order: top row first as stored).  The blocks are wrapped in a DDS
 * header and decoded by libregnum's LrgDdsImage (lrg_dds_image_decode()).
 */
gboolean
lf_dxt_decode(
	gboolean      dxt5,
	const guint8 *blocks,
	gsize         length,
	guint         width,
	guint         height,
	guint8       *rgba
);

/*
 * lf_block_flip_image:
 * Vertically flips a DXT1, DXT5 or BC7 image so its first block row is
 * the top of the picture, matching lf_unity_texture_decode().  Every
 * block has to flip exactly (the specification's partition, and an
 * anchor index that still fits).  FALSE leaves @dst undefined; the
 * caller decodes RGBA instead of inventing a block.
 */
gboolean
lf_block_flip_image(
	gint          format,
	const guint8 *src,
	guint8       *dst,
	guint         width,
	guint         height
);

/* ------------------------------------------------------------------ */
/* meshes                                                             */
/* ------------------------------------------------------------------ */

/* one submesh: a triangle list of indices into the mesh's vertices */
typedef struct {
	guint32 *indices;
	guint    n_indices;   /* a multiple of 3; 0 for a topology not drawn */
	gint     topology;    /* Unity MeshTopology: 0 triangles, 2 quads ... */
} LfUnitySubmesh;

/*
 * LfUnityMesh:
 * A decoded Unity Mesh in its own (Unity, left-handed, Y up) model
 * space: the vertex channels librefall draws, and the submeshes with
 * their base vertex applied and every index checked against the vertex
 * count.  Reference counted, immutable once decoded.
 */
typedef struct {
	gint            ref_count;
	gchar          *name;
	guint           n_vertices;
	gfloat         *positions;   /* 3 per vertex */
	gfloat         *normals;     /* 3 per vertex, NULL when absent */
	gfloat         *uvs;         /* TexCoord0, 2 per vertex, NULL when absent */
	guint8         *colors;      /* RGBA8 per vertex, NULL when absent */
	LfUnitySubmesh *submeshes;
	guint           n_submeshes;
	guint           n_triangles;
	gboolean        wide_indices; /* the index buffer was 32-bit */
} LfUnityMesh;

LfUnityMesh *lf_unity_mesh_ref(LfUnityMesh *mesh);
void         lf_unity_mesh_unref(LfUnityMesh *mesh);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfUnityMesh, lf_unity_mesh_unref)

/*
 * lf_unity_mesh_decode:
 * Decodes a Mesh object (@value, read through its type tree).  The
 * vertex buffer is m_VertexData's own bytes or, when those are empty,
 * @stream (the m_StreamData range of the resource node, read by the
 * caller; nullable).  @unity_version ("2019.4.40f1") picks the vertex
 * format table (Unity 2019 changed it).  Fails with
 * LF_ERROR_UNSUPPORTED for compressed meshes (m_MeshCompression) and
 * vertex formats it cannot convert, LF_ERROR_INVALID_DATA for channels,
 * streams, index buffers or submeshes that do not fit their buffers or
 * indices past the vertex count.
 */
LfUnityMesh *
lf_unity_mesh_decode(
	LfUnityValue  *value,
	const gchar   *unity_version,
	GBytes        *stream,
	GError       **error
);

/* half-precision float bits to float */
gfloat
lf_unity_half_to_float(guint16 bits);

/* ------------------------------------------------------------------ */
/* FSB5 (AudioClip resources)                                         */
/* ------------------------------------------------------------------ */

/* FSB5 codec ids ("mode") */
#define LF_FSB5_PCM8     (1)
#define LF_FSB5_PCM16    (2)
#define LF_FSB5_PCM24    (3)
#define LF_FSB5_PCM32    (4)
#define LF_FSB5_PCMFLOAT (5)
#define LF_FSB5_GCADPCM  (6)
#define LF_FSB5_IMAADPCM (7)
#define LF_FSB5_VAG      (8)
#define LF_FSB5_HEVAG    (9)
#define LF_FSB5_MPEG     (11)
#define LF_FSB5_VORBIS   (15)

/* a codec name for listings */
const gchar *
lf_fsb5_codec_name(guint32 mode);

/*
 * lf_fsb5_extract:
 * Extracts the first sample of an FSB5 bank: PCM8 / PCM16 / PCM24 /
 * PCM32 / PCM float become a PCM WAV file (@out_extension "wav"), MPEG
 * the raw MP3 frames ("mp3"); GC ADPCM, IMA ADPCM and the PlayStation VAG
 * and HEVAG become 16-bit PCM WAV (gaps G8; any channel count up to 8,
 * the bank's rate).  Vorbis becomes a 16-bit PCM WAV when the setup
 * header FMOD strips (only its CRC-32 is stored, in the VORBISDATA chunk)
 * is found in the setup directory (lf_fsb5_set_vorbis_setup_dir()), else
 * fails with LF_ERROR_NOT_FOUND naming the file it wanted; XMA, CELT,
 * ATRAC9 and xWMA fail with LF_ERROR_UNSUPPORTED (they need their
 * platform decoders).  Malformed banks fail with LF_ERROR_INVALID_DATA.
 * @out_codec receives the bank's codec.
 */
GBytes *
lf_fsb5_extract(
	const guint8  *data,
	gsize          length,
	const gchar  **out_extension,
	guint32       *out_codec,
	GError       **error
);

/*
 * lf_fsb5_set_vorbis_setup_dir:
 * gaps G8: the directory of Vorbis setup headers (setup_XXXXXXXX.bin,
 * eight lowercase hex digits of the header's CRC-32) lf_fsb5_extract()
 * looks in; NULL restores the default, <user data dir>/librefall/vorbis-setups.
 * Process wide (the bundle readers have no context).
 */
void
lf_fsb5_set_vorbis_setup_dir(const gchar *dir);

/* the directory in force (transfer none) */
const gchar *
lf_fsb5_get_vorbis_setup_dir(void);

/*
 * lf_fsb5_vorbis_setup_path:
 * The setup header file the first sample of an FSB5 Vorbis bank names
 * (lf_fsb5_get_vorbis_setup_dir()/setup_XXXXXXXX.bin), read from the
 * bank's header and its first sample's chunks (@length may stop after the
 * sample headers); NULL when the bank is not Vorbis, is cut before its
 * VORBISDATA chunk or has none.  Free with g_free().
 */
gchar *
lf_fsb5_vorbis_setup_path(
	const guint8 *data,
	gsize         length
);

/*
 * lf_vorbis_setup_can_regenerate:
 * Whether this build has libvorbis (LF_HAS_VORBISENC) to rebuild FMOD's
 * stripped Vorbis setup headers.
 */
gboolean
lf_vorbis_setup_can_regenerate(void);

/*
 * lf_vorbis_setup_regenerate:
 * The Vorbis setup header packet (type byte first, as libvorbis writes
 * it) whose CRC-32 is @crc: libvorbis' VBR encoder setup for @channels
 * and @rate at the quality (-0.1 .. 1.0, a hundredth apart) that gives
 * it.  LF_ERROR_NOT_FOUND when no quality does, LF_ERROR_UNSUPPORTED
 * without libvorbis (lf-vorbis-setup.c).
 */
GBytes *
lf_vorbis_setup_regenerate(
	guint32   crc,
	guint     channels,
	guint     rate,
	GError  **error
);

/*
 * lf_vorbis_setup_ensure:
 * TRUE when @path exists, or once the header with @crc is rebuilt
 * (lf_vorbis_setup_regenerate()) and written there (its directory made);
 * an existing file is left as it is.
 */
gboolean
lf_vorbis_setup_ensure(
	const gchar  *path,
	guint32       crc,
	guint         channels,
	guint         rate,
	GError      **error
);

/* CRC-32 (IEEE 802.3, reflected, the zlib one) of @data */
guint32
lf_crc32(
	const guint8 *data,
	gsize         length
);

/*
 * lf_fsb5_vorbis_to_ogg:
 * gaps G8: an Ogg Vorbis stream rebuilt from an FSB5 Vorbis sample: the
 * identification header (@channels, @rate, the 256 / 2048 sample blocks
 * FMOD's encoder uses), an empty comment header, @setup (the setup header
 * packet; a leading 0x05 is added when it starts at "vorbis") and the
 * sample's audio packets (@packets: little-endian u16 sizes, each followed
 * by its packet, until a size of 0 or the end), one packet a page, the
 * last page's granule position @frames.  LF_ERROR_INVALID_DATA for a
 * setup that is not one or a packet that runs past the end.
 */
GBytes *
lf_fsb5_vorbis_to_ogg(
	const guint8  *packets,
	gsize          length,
	guint          channels,
	guint          rate,
	guint64        frames,
	GBytes        *setup,
	GError       **error
);

G_END_DECLS

#endif /* LF_UNITY_PRIVATE_H */
