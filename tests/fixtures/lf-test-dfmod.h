/*
 * lf-test-dfmod.h - synthetic UnityFS / .dfmod bundles for the tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Writes minimal but structurally complete Daggerfall Unity mod bundles:
 * a UnityFS container (stored, LZ4, LZ4HC or LZMA blocks; blocks info
 * after the header or at the end), one serialized file with real type
 * trees (an AssetBundle with its m_Container, Texture2D, TextAsset,
 * AudioClip, MonoScript and Mesh objects), the .resS node for streamed
 * texture pixels and the .resource node for FSB5 sound banks.  Only our
 * own synthetic content; no Unity or Daggerfall data.
 */

#ifndef LF_TEST_DFMOD_H
#define LF_TEST_DFMOD_H

#include <glib.h>

G_BEGIN_DECLS

typedef enum {
	LF_TEST_DFMOD_TEXTURE,   /* Texture2D: format, width, height, data, streamed */
	LF_TEST_DFMOD_TEXT,      /* TextAsset: data */
	LF_TEST_DFMOD_AUDIO,     /* AudioClip: data is the FSB5 bank */
	LF_TEST_DFMOD_SCRIPT,    /* MonoScript */
	LF_TEST_DFMOD_MESH,      /* Mesh (only m_Name) */
	LF_TEST_DFMOD_TEXTURE_ARRAY  /* Texture2DArray (G8): format is the GraphicsFormat,
	                              * width, height, depth, data inline */
} LfTestDfmodKind;

typedef struct {
	LfTestDfmodKind  kind;
	const gchar     *name;       /* m_Name */
	const gchar     *container;  /* m_Container path, NULL to leave it out */
	gint             format;     /* textures: Unity TextureFormat */
	guint            width;
	guint            height;
	gboolean         streamed;   /* textures: pixels in the .resS node */
	GBytes          *data;       /* pixels / text / FSB5 bank */
	guint            depth;      /* texture arrays: layers */
} LfTestDfmodAsset;

typedef struct {
	guint32  sf_version;        /* serialized file version, 17 .. 22 (default 21) */
	guint    compression;       /* data blocks: 0 none, 1 lzma, 2 lz4, 3 lz4hc */
	guint    info_compression;  /* the blocks info, same codes */
	gboolean info_at_end;
	guint    block_size;        /* split the data into blocks this big (0: one) */
	gboolean no_type_trees;
} LfTestDfmodOptions;

/* the whole bundle file */
GBytes *lf_test_dfmod_build(const LfTestDfmodOptions *options,
                            const LfTestDfmodAsset *assets, guint n_assets);

/* writes the bundle to @path */
void lf_test_dfmod_write(const gchar *path, const LfTestDfmodOptions *options,
                         const LfTestDfmodAsset *assets, guint n_assets);

/* an FSB5 bank with one sample of @codec (2 = PCM16, 15 = Vorbis ...) */
GBytes *lf_test_fsb5(guint32 codec, guint channels, guint rate_index,
                     const guint8 *data, gsize length);

/*
 * The standard test mod: a ModInfo manifest (title "Test Mod", version
 * "1.2", author "librefall tests", one dependency "base-pack"), a 4x2
 * RGBA32 texture TEXTURE.210_3-0 stored inline, an 8x4 DXT1 texture
 * TEXTURE.302_1-0 streamed from .resS, a world-data JSON under
 * worlddata/, a CSV under a "text" folder, a PCM16 clip WATER and a
 * Vorbis clip MUSIC, a script and a mesh.  The pixel values are
 * documented in lf-test-dfmod.c.
 */
GBytes *lf_test_dfmod_standard(const LfTestDfmodOptions *options);

G_END_DECLS

#endif /* LF_TEST_DFMOD_H */
