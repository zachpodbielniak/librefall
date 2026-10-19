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
 * gaps G8: a mesh whose parts move without a skeleton: "Scene Root" holds
 * the NiTriShape "Scroll" (the quad's vertices and UVs) with an
 * NiUVController (u offset 0 -> 1 over 0 .. 1 s, looping), an
 * NiVisController (shown at 0, hidden from 1 s, looping over 0 .. 2 s)
 * and an NiGeomMorpherController (target 1 lifts every vertex by z 1,
 * weight 0 -> 1 over 0 .. 1 s, clamped), its NiMaterialProperty an
 * NiAlphaController (1 -> 0 over 0 .. 2 s, clamped); the
 * NiAutoNormalParticles "Sparks" with an NiParticleSystemController
 * (speed 10 straight up the emitter's axis, size 2, lifetime 1 s, 4 at
 * most, emitting 0 .. 5 s at 8 a second, its controller clamped over
 * 0 .. 10 s) from the node "Emitter" at
 * z 5, and the modifiers planar gravity (force 2, -Z), grow / fade
 * (0.5 s each) and a colour modifier (red -> blue, opaque -> clear)
 */
GBytes *lf_test_mw_nif_effects(void);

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

/* --- M14 bodies (the Morrowind layer) --- */

/*
 * a biped skeleton like base_anim.nif: "Bip01" -> "Bip01 Pelvis" (0 0 80)
 * -> "Bip01 Spine2" (z 100, with the attach node "Chest") -> "Bip01 R
 * UpperArm" (10 0 100) -> "Bip01 R Forearm" (10 0 80, attach "Right
 * Forearm") -> "Bip01 R Hand" (10 0 60, attach "Right Hand" and "Weapon
 * Bone" at 10 1 58), and the mirror image on the left (-10 ..., attach
 * "Left Forearm", "Left Hand"); no shapes
 */
GBytes *lf_test_mw_nif_biped(void);

/*
 * a skins file: the bones "Bip01 Spine2" (z 100) and "Bip01 R Hand"
 * (10 0 60) and two skinned shapes, "Tri Chest" (three vertices around
 * 0 0 100, weight 1 on the spine) and "Tri Right Hand 0" (three
 * vertices around 10 0 60, weight 1 on the hand), textures
 * "tx_test_skin.tga"
 */
GBytes *lf_test_mw_nif_skins(void);

/*
 * a rigid part: the shape @name, one triangle (1 0 0) (2 0 0) (1 0 1)
 * under a "Root" node, texture "tx_test_part.tga"
 */
GBytes *lf_test_mw_nif_rigid(const gchar *name);

/* an effect made only of a particle system's texture: "Root" with a
 * NiSourceTexture "tx_test_glow.tga" as a property and no shapes */
GBytes *lf_test_mw_nif_effect(void);

/*
 * a biped KF: text keys Idle (0 .. 1), WalkForward (1 .. 2),
 * WalkForward1h (2 .. 3), Idle1h (3 .. 4), WeaponOneHand Chop Start
 * (4), Chop Hit (4.5), "WeaponOneHand: Chop Small Follow Stop" with the
 * continuation line "Slash Start" (5), Slash Hit (5.5), Slash Small
 * Follow Stop (6) (no thrust), SpellCast Target Start (7), Target
 * Release (7.5), Target Stop (8), Jump (8 .. 9), and (gaps G8)
 * WeaponOneHand Equip Start (10) and Equip Stop (10.5), BowAndArrow
 * Shoot Start (11), Shoot Attach (11.25), Shoot Release (11.75), Shoot
 * Follow Stop (12), Shield Block Start (13) and Block Stop (14); tracks "Bip01"
 * (constant translation 5 0 0) and "Bip01 R UpperArm" (rotation
 * identity at 0, 90 degrees about X at 4.5, identity at 9)
 */
GBytes *lf_test_mw_kf_biped(void);

/*
 * gaps G8: a bow: the root "Bone01" holds the node "ArrowBone" at (0, 5,
 * 0) and the rigid triangle "W_Test_Bow" (texture "tx_test_part.tga")
 */
GBytes *lf_test_mw_nif_bow(void);

/*
 * a master for the body tests: RACE "Breton" (playable) and "Khajiit"
 * (beast); BODY skin parts for Breton men (chest and hand in
 * "b\test_skins.nif", "b_n_breton_m_hand.1st", forearm in
 * "b\test_forearm.nif", heads 01 and 02, hair 01, a vampire head) and
 * women (chest only), a Khajiit foot; armour parts "a_test_cuirass"
 * (chest), "a_test_helm" (head), "a_test_boot" (foot) and the clothing
 * part "c_test_shirt" (chest); ARMO "test_cuirass" (type 1), "test_helm"
 * (type 0), "test_boots" (type 5, both feet); CLOT "test_shirt";
 * WEAP "iron longsword" (model "w\test_sword.nif")
 */
GBytes *lf_test_mw_esm_bodies(void);

G_END_DECLS

#endif /* LF_TEST_MW_H */
