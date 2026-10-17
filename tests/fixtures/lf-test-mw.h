/*
 * lf-test-mw.h - synthetic Morrowind data for the hermetic tests:
 * TES3 BSA archives, ESM plugins, NIF meshes, KF animations, DDS
 * textures and fake install trees
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Everything is generated from the public format descriptions; no
 * Bethesda data is involved.  The canned files are tiny but valid and
 * exercise every feature the readers decode.
 */

#ifndef LF_TEST_MW_H
#define LF_TEST_MW_H

#include <glib.h>

G_BEGIN_DECLS

/* --- BSA --- */

/* a TES3 archive holding @n files (names stored with backslashes) */
GBytes *lf_test_mw_bsa(guint n, const gchar * const *names, GBytes * const *files);

/* --- ESM --- */

typedef struct _LfTestMwEsm LfTestMwEsm;

/* a plugin whose TES3 header carries these fields and masters */
LfTestMwEsm *lf_test_mw_esm_new(guint32 file_type, const gchar *author,
                                const gchar *description, const gchar * const *masters);
/* starts a record; the previous one (if any) is closed */
void lf_test_mw_esm_record(LfTestMwEsm *esm, const gchar *type, guint32 flags);
void lf_test_mw_esm_sub(LfTestMwEsm *esm, const gchar *type, const void *data, gsize size);
/* a NUL-terminated string subrecord */
void lf_test_mw_esm_sub_string(LfTestMwEsm *esm, const gchar *type, const gchar *text);
/* a fixed-size, NUL-padded string subrecord */
void lf_test_mw_esm_sub_fixed(LfTestMwEsm *esm, const gchar *type, const gchar *text, gsize size);
/* closes the last record, fills the header's record count, frees @esm */
GBytes *lf_test_mw_esm_finish(LfTestMwEsm *esm);

/* a master with one record of each typed kind, ids given in the .c */
GBytes *lf_test_mw_esm_sample(void);

/* --- NIF --- */

typedef struct _LfTestMwNif LfTestMwNif;

LfTestMwNif *lf_test_mw_nif_new(void);
/* starts a block of @type; returns its index; append the body to the buffer */
gint lf_test_mw_nif_block(LfTestMwNif *nif, const gchar *type);
GByteArray *lf_test_mw_nif_buffer(LfTestMwNif *nif);
/* appends the roots, fills the block count, frees @nif */
GBytes *lf_test_mw_nif_finish(LfTestMwNif *nif, guint n_roots, const gint32 *roots);

/* body writers (the 4.0.0.2 layouts) */
void lf_test_mw_nif_string(GByteArray *b, const gchar *s);
void lf_test_mw_nif_av(GByteArray *b, const gchar *name, gint32 extra, gint32 controller,
                       guint16 flags, const gfloat *translation, const gfloat *rotation,
                       gfloat scale, guint n_props, const gint32 *props);
void lf_test_mw_nif_refs(GByteArray *b, guint n, const gint32 *refs);
void lf_test_mw_nif_geometry_data(GByteArray *b, guint16 n_vertices, const gfloat *vertices,
                                  const gfloat *normals, const gfloat *colors,
                                  const gfloat *uvs);
void lf_test_mw_nif_time_controller(GByteArray *b, gint32 next, guint16 flags, gfloat start,
                                    gfloat stop, gint32 target);

/*
 * a textured, alpha-tested quad: "Scene Root" (texturing, material,
 * alpha properties) translated by (10, 0, 0) and rotated 90 degrees
 * about Z, holding the NiTriShape "Quad" (4 vertices, 2 triangles,
 * normals, UVs, colours, texture "tx_test.tga"), an NiTriStrips "Strip"
 * of the same quad, a hidden shape and a RootCollisionNode shape
 */
GBytes *lf_test_mw_nif_quad(void);

/*
 * a skinned mesh: "Bip01" -> "Bone A" (at z 10) and "Bone B" (at z 20);
 * the shape "Skin" (3 vertices) is weighted 1.0 to A, 0.5/0.5, 1.0 to B
 */
GBytes *lf_test_mw_nif_skinned(void);

/*
 * a KF: NiSequenceStreamHelper with text keys "Idle: Start" (0),
 * "Idle: Stop" (2), "Walk: Start" (2), "Walk: Stop" (4), and tracks
 * "Bone A" (linear translation 0 -> 10 over 0 .. 2 s, quaternion
 * rotation 0 -> 90 degrees about Z, scale 1 -> 2) and "Bone B"
 * (quadratic translation keys, constant scale)
 */
GBytes *lf_test_mw_kf(void);

/* --- DDS --- */

/* a w x h DXT1 file whose blocks are all solid @rgb565, with @mips levels */
GBytes *lf_test_mw_dds_dxt1(guint width, guint height, guint mips, guint16 rgb565);

/* --- install trees --- */

/*
 * a fake Morrowind install at @root: "Data Files" with Morrowind.esm,
 * Morrowind.bsa (one mesh and one texture), optionally Tribunal.esm and
 * Tribunal.bsa, and a Morrowind.ini listing them
 */
void lf_test_mw_write_install(const gchar *root, gboolean with_tribunal);

G_END_DECLS

#endif /* LF_TEST_MW_H */
