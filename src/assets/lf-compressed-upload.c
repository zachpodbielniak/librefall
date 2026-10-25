/*
 * lf-compressed-upload.c - GPU upload of flipped DXT and BC7 blocks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * DXT is a DDS image: raylib's loader keeps the blocks compressed and
 * uploads them with glCompressedTexImage2D.  BC7 is not a raylib format.
 * A 1x1 texture is created so graylib owns a GL name, that name is
 * deleted, and the BC7 image is uploaded onto a new name stored in the
 * same handle.  UnloadTexture deletes whatever id the handle holds.
 *
 * The blocks are already oriented so the first block row is the top of
 * the image (lf_block_flip_image()).  Only the top mip is uploaded.
 * Lower mips are generated on the GPU; a driver that refuses them keeps
 * one level and samples bilinear, so a failed mipmap does not report a
 * chain it does not have.
 */

#include "librefall.h"
#include "assets/lf-compressed-upload-private.h"
#include "formats/lf-unity-private.h"

#include <dlfcn.h>
#include <string.h>

#include <raylib.h>
#include <rlgl.h>

/*
 * grl_texture_get_handle() is not exported (hidden visibility).  The
 * instance layout is graylib's, and the handle is the first field after
 * the GObject parent.  A graylib that inserts a field ahead of it will
 * upload into the wrong place; the pixel oracle and the window run are
 * what catch that.
 */
struct _GrlTexture {
	GObject    parent_instance;
	Texture2D  handle;
	gboolean   valid;
	gboolean   owns_handle;
};

static Texture2D *
texture_handle(GrlTexture *texture)
{
	return &texture->handle;
}

#define CU_GL_TEXTURE_2D                 (0x0DE1u)
#define CU_GL_TEXTURE_MAG_FILTER         (0x2800u)
#define CU_GL_TEXTURE_MIN_FILTER         (0x2801u)
#define CU_GL_TEXTURE_WRAP_S             (0x2802u)
#define CU_GL_TEXTURE_WRAP_T             (0x2803u)
#define CU_GL_LINEAR                     (0x2601u)
#define CU_GL_REPEAT                     (0x2901u)
#define CU_GL_TEXTURE_MAX_LEVEL          (0x813Du)
#define CU_GL_INVALID_ENUM               (0x0500u)
#define CU_GL_COMPRESSED_RGBA_BPTC_UNORM (0x8E8Cu)

#define CU_DDS_HEADER_BYTES (4u + 124u)

typedef void (*CuGenFunc)(gint n, guint *textures);
typedef void (*CuDeleteFunc)(gint n, const guint *textures);
typedef void (*CuBindFunc)(guint target, guint texture);
typedef void (*CuParameteriFunc)(guint target, guint pname, gint param);
typedef void (*CuCompressedFunc)(guint target, gint level, guint internalformat,
                                 gint width, gint height, gint border,
                                 gint image_size, const void *data);
typedef void (*CuMipmapFunc)(guint target);
typedef guint (*CuErrorFunc)(void);

typedef struct {
	gboolean         tried;
	gboolean         ok;
	CuGenFunc        gen;
	CuDeleteFunc     del;
	CuBindFunc       bind;
	CuParameteriFunc  param;
	CuCompressedFunc compressed;
	CuMipmapFunc     mipmap;
	CuErrorFunc      error;
} CuGl;

static CuGl cu_gl;

/* a driver that rejected BPTC once will reject it again */
static gboolean bptc_missing;

static gboolean
gl_load(void)
{
	if (cu_gl.tried)
		return cu_gl.ok;
	cu_gl.tried = TRUE;
	cu_gl.gen = (CuGenFunc)dlsym(RTLD_DEFAULT, "glGenTextures");
	cu_gl.del = (CuDeleteFunc)dlsym(RTLD_DEFAULT, "glDeleteTextures");
	cu_gl.bind = (CuBindFunc)dlsym(RTLD_DEFAULT, "glBindTexture");
	cu_gl.param = (CuParameteriFunc)dlsym(RTLD_DEFAULT, "glTexParameteri");
	cu_gl.compressed = (CuCompressedFunc)dlsym(RTLD_DEFAULT, "glCompressedTexImage2D");
	cu_gl.mipmap = (CuMipmapFunc)dlsym(RTLD_DEFAULT, "glGenerateMipmap");
	cu_gl.error = (CuErrorFunc)dlsym(RTLD_DEFAULT, "glGetError");
	cu_gl.ok = cu_gl.gen != NULL && cu_gl.del != NULL && cu_gl.bind != NULL &&
	           cu_gl.param != NULL && cu_gl.compressed != NULL &&
	           cu_gl.mipmap != NULL && cu_gl.error != NULL;
	return cu_gl.ok;
}

/* a previous failed call must not be blamed on this upload */
static void
gl_clear_error(void)
{
	guint i;

	for (i = 0; i < 8; i++) {
		if (cu_gl.error() == 0)
			return;
	}
}

static void
dds_put_u32(
	guint8 *p,
	gsize   offset,
	guint32 v
){
	p[offset] = (guint8)(v & 0xff);
	p[offset + 1] = (guint8)((v >> 8) & 0xff);
	p[offset + 2] = (guint8)((v >> 16) & 0xff);
	p[offset + 3] = (guint8)((v >> 24) & 0xff);
}

/* one level, FourCC.  DXT1 uses the alpha flag so 1-bit punch-through survives. */
static GrlTexture *
upload_dxt(
	gboolean      dxt5,
	const guint8 *blocks,
	gsize         size,
	guint         width,
	guint         height
){
	g_autoptr(GrlImage) image = NULL;
	g_autofree guint8 *buffer = NULL;
	GrlTexture *texture;
	gint format;

	buffer = (guint8 *)g_malloc0(CU_DDS_HEADER_BYTES + size);
	dds_put_u32(buffer, 0, 0x20534444u);
	dds_put_u32(buffer, 4, 124);
	dds_put_u32(buffer, 8, 0x1u | 0x2u | 0x4u | 0x1000u | 0x80000u);
	dds_put_u32(buffer, 12, height);
	dds_put_u32(buffer, 16, width);
	dds_put_u32(buffer, 20, (guint32)size);
	dds_put_u32(buffer, 28, 1);
	dds_put_u32(buffer, 76, 32);
	dds_put_u32(buffer, 80, dxt5 ? 0x4u : 0x5u);
	memcpy(buffer + 84, dxt5 ? "DXT5" : "DXT1", 4);
	dds_put_u32(buffer, 108, 0x1000u);
	memcpy(buffer + CU_DDS_HEADER_BYTES, blocks, size);

	image = grl_image_new_from_memory(".dds", buffer, CU_DDS_HEADER_BYTES + size);
	if (image == NULL)
		return NULL;
	format = grl_image_get_format(image);
	if (format < GRL_PIXELFORMAT_COMPRESSED_DXT1_RGB ||
	    grl_image_get_width(image) != (gint)width ||
	    grl_image_get_height(image) != (gint)height)
		return NULL;
	texture = grl_texture_new_from_image(image);
	return texture;
}

/* graylib has no BC7 format: replace the placeholder's GL name */
static GrlTexture *
upload_bc7(
	const guint8 *blocks,
	gsize         size,
	guint         width,
	guint         height
){
	g_autoptr(GrlImage) image = NULL;
	GrlTexture *texture;
	Texture2D *handle;
	guint8 px[4];
	guint old_id;
	guint new_id;
	guint err;

	if (bptc_missing)
		return NULL;

	px[0] = 0;
	px[1] = 0;
	px[2] = 0;
	px[3] = 255;
	image = grl_image_new_from_pixels(1, 1, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
	if (image == NULL)
		return NULL;
	texture = grl_texture_new_from_image(image);
	if (texture == NULL)
		return NULL;
	handle = texture_handle(texture);
	if (handle == NULL || handle->id == 0) {
		g_object_unref(texture);
		return NULL;
	}

	gl_clear_error();
	old_id = handle->id;
	cu_gl.del(1, &old_id);
	handle->id = 0;
	new_id = 0;
	cu_gl.gen(1, &new_id);
	if (new_id == 0) {
		g_object_unref(texture);
		return NULL;
	}
	handle->id = new_id;
	cu_gl.bind(CU_GL_TEXTURE_2D, new_id);
	cu_gl.compressed(CU_GL_TEXTURE_2D, 0, CU_GL_COMPRESSED_RGBA_BPTC_UNORM,
	                 (gint)width, (gint)height, 0, (gint)size, blocks);
	err = cu_gl.error();
	if (err != 0) {
		if (err == CU_GL_INVALID_ENUM)
			bptc_missing = TRUE;
		g_object_unref(texture);
		return NULL;
	}
	handle->width = (int)width;
	handle->height = (int)height;
	handle->mipmaps = 1;
	return texture;
}

/* levels a full chain would have, including the top */
static gint
mip_count(
	guint width,
	guint height
){
	guint m;
	gint levels;

	m = MAX(width, height);
	levels = 1;
	while (m > 1) {
		m >>= 1;
		levels++;
	}
	return levels;
}

/*
 * finish_texture:
 * Generates the mip chain when the surface wants one, then the sampling.
 * A failed glGenerateMipmap leaves mipmaps at 1 so libregnum does not
 * generate them again and report levels that were never stored.
 */
static void
finish_texture(
	GrlTexture *texture,
	gboolean    cutout,
	gint        sampling
){
	Texture2D *handle;
	guint err;
	gint levels;
	gboolean mips;

	handle = texture_handle(texture);
	if (handle == NULL || handle->id == 0)
		return;

	mips = FALSE;
	cu_gl.bind(CU_GL_TEXTURE_2D, handle->id);
	cu_gl.param(CU_GL_TEXTURE_2D, CU_GL_TEXTURE_WRAP_S, (gint)CU_GL_REPEAT);
	cu_gl.param(CU_GL_TEXTURE_2D, CU_GL_TEXTURE_WRAP_T, (gint)CU_GL_REPEAT);
	if (!cutout) {
		gl_clear_error();
		cu_gl.param(CU_GL_TEXTURE_2D, CU_GL_TEXTURE_MIN_FILTER, (gint)CU_GL_LINEAR);
		cu_gl.param(CU_GL_TEXTURE_2D, CU_GL_TEXTURE_MAG_FILTER, (gint)CU_GL_LINEAR);
		cu_gl.mipmap(CU_GL_TEXTURE_2D);
		err = cu_gl.error();
		if (err == 0) {
			levels = mip_count((guint)handle->width, (guint)handle->height);
			handle->mipmaps = levels;
			cu_gl.param(CU_GL_TEXTURE_2D, CU_GL_TEXTURE_MAX_LEVEL, levels - 1);
			mips = TRUE;
		} else {
			handle->mipmaps = 1;
			cu_gl.param(CU_GL_TEXTURE_2D, CU_GL_TEXTURE_MAX_LEVEL, 0);
		}
	} else {
		handle->mipmaps = 1;
		cu_gl.param(CU_GL_TEXTURE_2D, CU_GL_TEXTURE_MAX_LEVEL, 0);
	}

	grl_texture_set_wrap(texture, GRL_TEXTURE_WRAP_REPEAT);
	if (cutout) {
		grl_texture_set_filter(texture, GRL_TEXTURE_FILTER_POINT);
		return;
	}
	/* mipmapped sampling would call glGenerateMipmap again when the
	 * texture still reports one level, and that call ignores errors */
	if (!mips && (sampling == LRG_TEXTURE_SAMPLING_POINT_MIPMAPPED ||
	              sampling == LRG_TEXTURE_SAMPLING_TRILINEAR)) {
		grl_texture_set_filter(texture, GRL_TEXTURE_FILTER_BILINEAR);
		return;
	}
	lrg_texture_set_sampling(texture, (LrgTextureSampling)sampling);
}

GrlTexture *
lf_compressed_upload(
	gint          format,
	const guint8 *blocks,
	gsize         size,
	guint         width,
	guint         height,
	gboolean      cutout,
	gint          sampling
){
	GrlTexture *texture;
	gsize need;

	if (!IsWindowReady() || blocks == NULL || size == 0)
		return NULL;
	if (width == 0 || height == 0 || (width & 3u) != 0 || (height & 3u) != 0)
		return NULL;
	if (!gl_load())
		return NULL;
	need = lf_unity_texture_level_size(format, width, height);
	if (need == 0 || size < need)
		return NULL;

	texture = NULL;
	if (format == LF_UNITY_TEX_DXT1 || format == LF_UNITY_TEX_DXT5)
		texture = upload_dxt(format == LF_UNITY_TEX_DXT5, blocks, need, width, height);
	else if (format == LF_UNITY_TEX_BC7)
		texture = upload_bc7(blocks, need, width, height);
	if (texture == NULL)
		return NULL;
	finish_texture(texture, cutout, sampling);
	return texture;
}
