/*
 * test-mw-effects.c - Morrowind NIF controllers and particle systems at
 * run time (gaps G8): controller timing, UV scroll, visibility, material
 * alpha, morph targets, and particles born, moved, grown, faded,
 * coloured and dying
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The NIF is lf_test_mw_nif_effects() from tests/fixtures/lf-test-mw.c;
 * the values asserted are the ones documented there.
 */

#include <librefall.h>
#include <math.h>
#include <string.h>

#include "mw/lf-mw-effects-private.h"
#include "fixtures/lf-test-writer.h"
#include "fixtures/lf-test-mw.h"

#define EPS (1e-4)

/* the fixture's mesh */
static LfMwMesh *
effects_mesh(void)
{
	g_autoptr(GBytes) bytes = lf_test_mw_nif_effects();
	g_autoptr(LfMwNif) nif = NULL;
	g_autoptr(GError) error = NULL;
	LfMwMesh *mesh;

	nif = lf_mw_nif_new_from_bytes(bytes, "effects.nif", &error);
	g_assert_no_error(error);
	g_assert_nonnull(nif);
	mesh = lf_mw_mesh_new_from_nif(nif, &error);
	g_assert_no_error(error);
	g_assert_nonnull(mesh);
	return mesh;
}

/* loop, reverse, clamp and an inactive controller */
static void
test_timing(void)
{
	NifBlock block;
	LfMwTiming timing;

	memset(&block, 0, sizeof block);
	block.frequency = 1.0f;
	block.start_time = 1.0f;
	block.stop_time = 3.0f;

	block.flags = 0x8;
	lf_mw_timing_from_block(&block, &timing);
	g_assert_cmpuint(timing.cycle, ==, 0);
	g_assert_true(timing.active);
	g_assert_cmpfloat_with_epsilon(lf_mw_timing_apply(&timing, 2.5f), 2.5, EPS);
	g_assert_cmpfloat_with_epsilon(lf_mw_timing_apply(&timing, 3.5f), 1.5, EPS);
	g_assert_cmpfloat_with_epsilon(lf_mw_timing_apply(&timing, 0.5f), 2.5, EPS);

	block.flags = 0x8 | (1 << 1);
	lf_mw_timing_from_block(&block, &timing);
	g_assert_cmpuint(timing.cycle, ==, 1);
	g_assert_cmpfloat_with_epsilon(lf_mw_timing_apply(&timing, 3.5f), 2.5, EPS);
	g_assert_cmpfloat_with_epsilon(lf_mw_timing_apply(&timing, 5.5f), 1.5, EPS);

	block.flags = 0x8 | (2 << 1);
	lf_mw_timing_from_block(&block, &timing);
	g_assert_cmpfloat_with_epsilon(lf_mw_timing_apply(&timing, 9.0f), 3.0, EPS);
	g_assert_cmpfloat_with_epsilon(lf_mw_timing_apply(&timing, 0.0f), 1.0, EPS);

	/* frequency and phase */
	block.frequency = 2.0f;
	block.phase = 0.5f;
	lf_mw_timing_from_block(&block, &timing);
	g_assert_cmpfloat_with_epsilon(lf_mw_timing_apply(&timing, 1.0f), 2.5, EPS);

	/* inactive: held at the start */
	block.flags = 0;
	lf_mw_timing_from_block(&block, &timing);
	g_assert_false(timing.active);
	g_assert_cmpfloat_with_epsilon(lf_mw_timing_apply(&timing, 2.0f), 1.0, EPS);

	/* a broken span holds too */
	block.flags = 0x8;
	block.stop_time = NAN;
	lf_mw_timing_from_block(&block, &timing);
	g_assert_cmpfloat_with_epsilon(lf_mw_timing_apply(&timing, 2.0f), 1.0, EPS);
}

/* the shape's UV scroll, visibility, alpha and morph */
static void
test_shape_controls(void)
{
	g_autoptr(LfMwMesh) mesh = effects_mesh();
	const LfMwShapeControls *controls;
	LfMwShapeState state;
	gfloat morphed[12];
	guint v;

	g_assert_cmpuint(lf_mw_mesh_get_submesh_count(mesh), ==, 1);
	g_assert_cmpstr(lf_mw_mesh_get_submesh_name(mesh, 0), ==, "Scroll");
	controls = lf_mw_mesh_get_submesh_controls(mesh, 0);
	g_assert_nonnull(controls);

	lf_mw_shape_controls_eval(controls, 0.0f, &state);
	g_assert_true(state.visible);
	g_assert_true(state.has_uv);
	g_assert_false(state.has_color);
	g_assert_cmpfloat_with_epsilon(state.uv_offset[0], 0.0, EPS);
	g_assert_cmpfloat_with_epsilon(state.uv_offset[1], 0.0, EPS);
	g_assert_cmpfloat_with_epsilon(state.uv_scale[0], 1.0, EPS);
	g_assert_cmpfloat_with_epsilon(state.alpha, 1.0, EPS);

	lf_mw_shape_controls_eval(controls, 0.5f, &state);
	g_assert_true(state.visible);
	g_assert_cmpfloat_with_epsilon(state.uv_offset[0], 0.5, EPS);
	g_assert_cmpfloat_with_epsilon(state.alpha, 0.75, EPS);

	/* hidden from 1 s; the UVs loop; the alpha keeps fading */
	lf_mw_shape_controls_eval(controls, 1.25f, &state);
	g_assert_false(state.visible);
	g_assert_cmpfloat_with_epsilon(state.uv_offset[0], 0.25, EPS);
	g_assert_cmpfloat_with_epsilon(state.alpha, 0.375, EPS);

	/* the visibility loops back; the alpha stays clamped at its end */
	lf_mw_shape_controls_eval(controls, 2.5f, &state);
	g_assert_true(state.visible);
	g_assert_cmpfloat_with_epsilon(state.alpha, 0.0, EPS);

	/* the morph lifts every vertex by its weight */
	g_assert_cmpuint(lf_mw_shape_controls_get_morph_vertices(controls), ==, 4);
	g_assert_true(lf_mw_shape_controls_morph(controls, 0.5f, morphed));
	for (v = 0; v < 4; v++)
		g_assert_cmpfloat_with_epsilon(morphed[3 * v + 2], 0.5, EPS);
	g_assert_cmpfloat_with_epsilon(morphed[3], 1.0, EPS);
	g_assert_true(lf_mw_shape_controls_morph(controls, 7.0f, morphed));
	for (v = 0; v < 4; v++)
		g_assert_cmpfloat_with_epsilon(morphed[3 * v + 2], 1.0, EPS);

	/* no controls: the neutral state */
	lf_mw_shape_controls_eval(NULL, 1.0f, &state);
	g_assert_true(state.visible);
	g_assert_false(state.has_uv);
	g_assert_cmpfloat_with_epsilon(state.alpha, 1.0, EPS);
	g_assert_false(lf_mw_shape_controls_morph(NULL, 1.0f, morphed));
	g_assert_cmpuint(lf_mw_shape_controls_get_morph_vertices(NULL), ==, 0);

	/* the plain quad has none */
	{
		g_autoptr(GBytes) bytes = lf_test_mw_nif_quad();
		g_autoptr(LfMwNif) nif = lf_mw_nif_new_from_bytes(bytes, "quad.nif", NULL);
		g_autoptr(LfMwMesh) quad = lf_mw_mesh_new_from_nif(nif, NULL);
		guint i;

		g_assert_nonnull(quad);
		for (i = 0; i < lf_mw_mesh_get_submesh_count(quad); i++)
			g_assert_null(lf_mw_mesh_get_submesh_controls(quad, i));
		g_assert_cmpuint(lf_mw_mesh_get_particle_system_count(quad), ==, 0);
	}
}

/* the particles: births, flight, gravity, grow / fade, colour, death */
static void
test_particles(void)
{
	g_autoptr(LfMwMesh) mesh = effects_mesh();
	const LfMwParticleSystem *system;
	const LfMwParticle *list;
	LfMwParticles *run;
	guint n;
	guint i;
	guint step;

	g_assert_cmpuint(lf_mw_mesh_get_particle_system_count(mesh), ==, 1);
	g_assert_null(lf_mw_mesh_get_particle_system(mesh, 1));
	system = lf_mw_mesh_get_particle_system(mesh, 0);
	g_assert_nonnull(system);
	g_assert_cmpuint(lf_mw_particle_system_get_max(system), ==, 4);
	g_assert_true(lf_mw_particle_system_is_additive(system));
	g_assert_null(lf_mw_particle_system_get_texture(system));

	run = lf_mw_particles_new(system, 7);
	list = lf_mw_particles_get(run, &n);
	g_assert_cmpuint(n, ==, 0);

	/* a quarter second at 8 a second: two, at the emitter */
	lf_mw_particles_advance(run, 0.25f);
	g_assert_cmpfloat_with_epsilon(lf_mw_particles_get_time(run), 0.25, EPS);
	list = lf_mw_particles_get(run, &n);
	g_assert_cmpuint(n, ==, 2);
	for (i = 0; i < n; i++) {
		g_assert_cmpfloat_with_epsilon(list[i].position[0], 0.0, EPS);
		g_assert_cmpfloat_with_epsilon(list[i].position[2], 5.0, EPS);
		g_assert_cmpfloat_with_epsilon(list[i].velocity[2], 10.0, EPS);
		g_assert_cmpfloat_with_epsilon(list[i].lifetime, 1.0, EPS);
	}

	/* another: they rise, slowed by gravity, half grown, reddish-blue */
	lf_mw_particles_advance(run, 0.25f);
	list = lf_mw_particles_get(run, &n);
	g_assert_cmpuint(n, ==, 4);
	for (i = 0; i < n; i++) {
		if (list[i].age < 0.1f)
			continue;
		g_assert_cmpfloat_with_epsilon(list[i].age, 0.25, EPS);
		g_assert_cmpfloat_with_epsilon(list[i].velocity[2], 9.5, EPS);
		g_assert_cmpfloat_with_epsilon(list[i].position[2], 5.0 + 9.5 * 0.25, EPS);
		g_assert_cmpfloat_with_epsilon(list[i].size, 1.0, EPS);
		g_assert_cmpfloat_with_epsilon(list[i].color[0], 0.75, EPS);
		g_assert_cmpfloat_with_epsilon(list[i].color[2], 0.25, EPS);
		g_assert_cmpfloat_with_epsilon(list[i].color[3], 0.75, EPS);
	}

	/* never more than the controller's count */
	for (step = 0; step < 12; step++) {
		lf_mw_particles_advance(run, 0.1f);
		(void)lf_mw_particles_get(run, &n);
		g_assert_cmpuint(n, <=, 4);
	}
	g_assert_cmpuint(n, >, 0);

	/* past the emitter's stop they all die out; a huge step is clamped */
	for (step = 0; step < 40; step++)
		lf_mw_particles_advance(run, 1000.0f);
	g_assert_cmpfloat_with_epsilon(lf_mw_particles_get_time(run), 0.5 + 1.2 + 40 * 0.25, 1e-3);
	(void)lf_mw_particles_get(run, &n);
	g_assert_cmpuint(n, ==, 0);

	/* nothing for a zero or negative step */
	lf_mw_particles_advance(run, 0.0f);
	lf_mw_particles_advance(run, -1.0f);
	g_assert_cmpfloat_with_epsilon(lf_mw_particles_get_time(run), 0.5 + 1.2 + 40 * 0.25, 1e-3);
	lf_mw_particles_free(run);
	lf_mw_particles_free(NULL);
}

/* the same seed flies the same way */
static void
test_particles_seeded(void)
{
	g_autoptr(LfMwMesh) mesh = effects_mesh();
	const LfMwParticleSystem *system = lf_mw_mesh_get_particle_system(mesh, 0);
	LfMwParticles *a = lf_mw_particles_new(system, 42);
	LfMwParticles *b = lf_mw_particles_new(system, 42);
	const LfMwParticle *la;
	const LfMwParticle *lb;
	guint na;
	guint nb;
	guint step;

	for (step = 0; step < 10; step++) {
		lf_mw_particles_advance(a, 0.05f * (gfloat)(step + 1));
		lf_mw_particles_advance(b, 0.05f * (gfloat)(step + 1));
	}
	la = lf_mw_particles_get(a, &na);
	lb = lf_mw_particles_get(b, &nb);
	g_assert_cmpuint(na, ==, nb);
	g_assert_cmpmem(la, na * sizeof *la, lb, nb * sizeof *lb);
	lf_mw_particles_free(a);
	lf_mw_particles_free(b);
}

/* truncations and flipped bytes of the effects NIF fail cleanly */
static void
test_effects_fuzz(void)
{
	g_autoptr(GBytes) bytes = lf_test_mw_nif_effects();
	g_autoptr(GRand) rand = g_rand_new_with_seed(808);
	const guint8 *data;
	gsize size;
	gsize cut;
	guint round;

	data = g_bytes_get_data(bytes, &size);
	for (cut = 0; cut < size; cut += 7) {
		g_autoptr(GBytes) part = g_bytes_new(data, cut);
		g_autoptr(GError) error = NULL;
		g_autoptr(LfMwNif) nif = lf_mw_nif_new_from_bytes(part, "cut.nif", &error);

		g_assert_null(nif);
		g_assert_nonnull(error);
	}
	for (round = 0; round < 300; round++) {
		g_autofree guint8 *copy = g_memdup2(data, size);
		g_autoptr(GBytes) flipped = NULL;
		g_autoptr(LfMwNif) nif = NULL;
		guint k;

		for (k = 0; k < 4; k++)
			copy[g_rand_int_range(rand, 0, (gint32)size)] ^= (guint8)g_rand_int_range(rand, 1, 256);
		flipped = g_bytes_new(copy, size);
		nif = lf_mw_nif_new_from_bytes(flipped, "flipped.nif", NULL);
		if (nif != NULL) {
			g_autoptr(LfMwMesh) mesh = lf_mw_mesh_new_from_nif(nif, NULL);

			if (mesh != NULL && lf_mw_mesh_get_particle_system_count(mesh) > 0) {
				LfMwParticles *run = lf_mw_particles_new(lf_mw_mesh_get_particle_system(mesh, 0), 1);

				lf_mw_particles_advance(run, 0.25f);
				lf_mw_particles_advance(run, 0.25f);
				lf_mw_particles_free(run);
			}
			if (mesh != NULL && lf_mw_mesh_get_submesh_count(mesh) > 0) {
				const LfMwShapeControls *controls = lf_mw_mesh_get_submesh_controls(mesh, 0);
				LfMwShapeState state;
				gfloat out[3 * 65536 / 64];

				lf_mw_shape_controls_eval(controls, 0.7f, &state);
				if (lf_mw_shape_controls_get_morph_vertices(controls) <= G_N_ELEMENTS(out) / 3)
					(void)lf_mw_shape_controls_morph(controls, 0.7f, out);
			}
		}
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/mw/effects/timing", test_timing);
	g_test_add_func("/mw/effects/shape-controls", test_shape_controls);
	g_test_add_func("/mw/effects/particles", test_particles);
	g_test_add_func("/mw/effects/particles-seeded", test_particles_seeded);
	g_test_add_func("/mw/effects/fuzz", test_effects_fuzz);
	return g_test_run();
}
