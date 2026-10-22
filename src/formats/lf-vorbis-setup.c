/*
 * lf-vorbis-setup.c - FMOD's stripped Vorbis setup headers, rebuilt with libvorbis
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * FMOD drops a Vorbis sample's setup header (the codebooks, floors,
 * residues, mappings and modes) and keeps only its CRC-32 (gaps G8,
 * lf-unity-texture.c).  FMOD encodes with libvorbis, whose setup header
 * is a pure function of the channel count, the rate and the VBR quality,
 * so the header is found again by encoding the headers of an empty
 * stream at each quality FMOD can choose and keeping the one whose
 * packet has that CRC.  No table taken from FMOD is used.  The search
 * covers libvorbis' whole VBR range (-0.1 .. 1.0) in steps of 0.01, the
 * resolution of FMOD's 1 .. 100 quality setting.
 *
 * libvorbis is optional (Fedora: libvorbis-devel); without it nothing is
 * rebuilt and a header has to be placed in the setup directory by hand.
 */

#include "librefall.h"
#include "formats/lf-unity-private.h"

#include <errno.h>
#include <glib/gstdio.h>

#ifdef LF_HAS_VORBISENC
#include <vorbis/vorbisenc.h>
#endif

/* the qualities searched: -0.10 .. 1.00, a hundredth apart */
#define QUALITY_FIRST (-10)
#define QUALITY_LAST  (100)

gboolean
lf_vorbis_setup_can_regenerate(void)
{
#ifdef LF_HAS_VORBISENC
	return TRUE;
#else
	return FALSE;
#endif
}

GBytes *
lf_vorbis_setup_regenerate(
	guint32   crc,
	guint     channels,
	guint     rate,
	GError  **error
){
#ifdef LF_HAS_VORBISENC
	gint q;

	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (channels == 0 || channels > 255 || rate == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "no Vorbis setup header for %u channels at %u Hz", channels, rate);
		return NULL;
	}
	for (q = QUALITY_FIRST; q <= QUALITY_LAST; q++) {
		vorbis_info vi;
		vorbis_comment vc;
		vorbis_dsp_state vd;
		ogg_packet id;
		ogg_packet comment;
		ogg_packet setup;
		GBytes *found;

		/* a rate or channel count the encoder has no mode for at this
		 * quality is skipped, not an error */
		vorbis_info_init(&vi);
		if (vorbis_encode_init_vbr(&vi, (long)channels, (long)rate, (gfloat)q / 100.0f) != 0) {
			vorbis_info_clear(&vi);
			continue;
		}
		vorbis_comment_init(&vc);
		found = NULL;
		if (vorbis_analysis_init(&vd, &vi) == 0) {
			if (vorbis_analysis_headerout(&vd, &vc, &id, &comment, &setup) == 0 && setup.bytes > 0 &&
			    lf_crc32((const guint8 *)setup.packet, (gsize)setup.bytes) == crc)
				found = g_bytes_new(setup.packet, (gsize)setup.bytes);
			vorbis_dsp_clear(&vd);
		}
		vorbis_comment_clear(&vc);
		vorbis_info_clear(&vi);
		if (found != NULL)
			return found;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
	            "no libvorbis quality from %.2f to %.2f gives a setup header with CRC-32 %08x "
	            "for %u channels at %u Hz",
	            QUALITY_FIRST / 100.0, QUALITY_LAST / 100.0, crc, channels, rate);
	return NULL;
#else
	(void)crc;
	(void)channels;
	(void)rate;
	g_set_error_literal(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
	                    "this build has no libvorbis (Fedora: libvorbis-devel) to rebuild Vorbis "
	                    "setup headers");
	return NULL;
#endif
}

gboolean
lf_vorbis_setup_ensure(
	const gchar  *path,
	guint32       crc,
	guint         channels,
	guint         rate,
	GError      **error
){
	g_autoptr(GBytes) setup = NULL;
	g_autofree gchar *dir = NULL;

	g_return_val_if_fail(path != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* a header already there (the player's own, or one rebuilt before)
	 * is used as it is: a wrong one is reported where it is read */
	if (g_file_test(path, G_FILE_TEST_EXISTS))
		return TRUE;
	setup = lf_vorbis_setup_regenerate(crc, channels, rate, error);
	if (setup == NULL)
		return FALSE;
	/* kept for the next start: the search costs a hundred encoder setups */
	dir = g_path_get_dirname(path);
	if (g_mkdir_with_parents(dir, 0755) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", dir, g_strerror(errno));
		return FALSE;
	}
	return g_file_set_contents(path, g_bytes_get_data(setup, NULL), (gssize)g_bytes_get_size(setup), error);
}
