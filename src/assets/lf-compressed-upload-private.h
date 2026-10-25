/*
 * lf-compressed-upload-private.h - GPU upload of flipped DXT and BC7 blocks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed.  Included by the asset store only.
 */

#ifndef LF_COMPRESSED_UPLOAD_PRIVATE_H
#define LF_COMPRESSED_UPLOAD_PRIVATE_H

#include <glib.h>
#include <graylib.h>

G_BEGIN_DECLS

/*
 * lf_compressed_upload:
 * Uploads already-flipped @blocks (top mip only) as a GPU texture.
 * @format is LF_UNITY_TEX_DXT1, LF_UNITY_TEX_DXT5 or LF_UNITY_TEX_BC7.
 * DXT goes through a DDS image, which raylib keeps compressed.  BC7 is
 * uploaded with glCompressedTexImage2D; a driver without BPTC returns
 * NULL and later BC7 calls fail the same way without another try.
 * Mipmaps are generated on the GPU when @cutout is FALSE.  @sampling is
 * an LrgTextureSampling value.  NULL on any failure, including no window.
 */
GrlTexture *
lf_compressed_upload(
	gint          format,
	const guint8 *blocks,
	gsize         size,
	guint         width,
	guint         height,
	gboolean      cutout,
	gint          sampling
);

G_END_DECLS

#endif /* LF_COMPRESSED_UPLOAD_PRIVATE_H */
