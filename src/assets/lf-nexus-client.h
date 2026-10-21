/*
 * lf-nexus-client.h - download the player's asset packs from Nexus Mods
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The Nexus Mods v1 REST API over libsoup 3, with the player's own API
 * key: validate the key, list a page's files, ask for a download link
 * (premium accounts, or any account with an nxm:// link's key), download
 * the archive and hand it to the #LfAssetStore.  Nothing is
 * redistributed: the archive comes from the author's page to the
 * player's disk.  See docs/assets/fetching.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_NEXUS_CLIENT_H
#define LF_NEXUS_CLIENT_H

#include <glib-object.h>
#include "lf-types.h"
#include "assets/lf-asset-catalog.h"
#include "assets/lf-asset-store.h"

G_BEGIN_DECLS

/**
 * LF_NEXUS_DEFAULT_URL:
 *
 * The default of assets.nexus-url: the Nexus Mods API.
 */
#define LF_NEXUS_DEFAULT_URL "https://api.nexusmods.com"

/**
 * LF_NEXUS_KEY_ENV:
 *
 * The environment variable whose value is used as the API key before
 * the key file is read.
 */
#define LF_NEXUS_KEY_ENV "NEXUS_API_KEY"

#define LF_TYPE_NEXUS_FILE (lf_nexus_file_get_type())

typedef struct _LfNexusFile LfNexusFile;

/**
 * LfNexusFile:
 * @file_id: the file's id on its page
 * @name: the file's display name ("World of Daggerfall")
 * @version: (nullable): its version
 * @category: (nullable): its category ("MAIN", "OPTIONAL", "OLD_VERSION" ...)
 * @file_name: (nullable): the archive's file name
 * @uploaded: when it was uploaded, seconds since the Unix epoch
 * @size: its size in bytes, 0 when unknown
 *
 * One row of a page's files.json.  A boxed type (copied).
 */
struct _LfNexusFile {
	guint    file_id;
	gchar   *name;
	gchar   *version;
	gchar   *category;
	gchar   *file_name;
	gint64   uploaded;
	guint64  size;
};

GType
lf_nexus_file_get_type(void) G_GNUC_CONST;

/**
 * lf_nexus_file_copy:
 * @self: an #LfNexusFile
 *
 * Returns: (transfer full): a copy
 */
LfNexusFile *
lf_nexus_file_copy(const LfNexusFile *self);

/**
 * lf_nexus_file_free:
 * @self: (nullable): an #LfNexusFile
 */
void
lf_nexus_file_free(LfNexusFile *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfNexusFile, lf_nexus_file_free)

/**
 * lf_nexus_pick_file:
 * @pack: the pack
 * @files: (element-type LfNexusFile): the page's files
 *
 * Returns: (transfer none) (nullable): the newest (upload time) file of
 *   category MAIN that lf_asset_pack_matches_file() accepts, or %NULL
 */
LfNexusFile *
lf_nexus_pick_file(
	LfAssetPack *pack,
	GPtrArray   *files
);

/**
 * lf_nexus_parse_nxm:
 * @uri: a link of the site's "Mod Manager Download" button,
 *   `nxm://daggerfallunity/mods/MOD/files/FILE?key=K&expires=E&user_id=U`
 * @domain: (nullable): the game domain the link must name, %NULL for any
 * @nexus_mod: (out): the mod number
 * @file_id: (out): the file id
 * @key: (out) (transfer full) (nullable): the link's key, or %NULL
 * @expires: (out): the link's expiry (Unix seconds), 0 when absent
 * @error: return location for a #GError
 *
 * Returns: %TRUE, or %FALSE with %LF_ERROR_INVALID_DATA
 */
gboolean
lf_nexus_parse_nxm(
	const gchar  *uri,
	const gchar  *domain,
	guint        *nexus_mod,
	guint        *file_id,
	gchar       **key,
	gint64       *expires,
	GError      **error
);

/**
 * lf_nexus_read_api_key:
 * @config: the configuration (assets.nexus-key-file)
 * @source: (out) (optional) (transfer full) (nullable): where the key
 *   came from (the variable's name or the file's path); never the key
 * @error: return location for a #GError
 *
 * $NEXUS_API_KEY when set and not empty, otherwise the first line of
 * assets.nexus-key-file (default $XDG_CONFIG_HOME/librefall/nexus-api-key),
 * whitespace trimmed.  A key file others can read is used, and a
 * message says to chmod 600 it.
 *
 * Returns: (transfer full) (nullable): the key, or %NULL with
 *   %LF_ERROR_NOT_FOUND saying where to put one
 */
gchar *
lf_nexus_read_api_key(
	LfConfig  *config,
	gchar    **source,
	GError   **error
);

#define LF_TYPE_NEXUS_CLIENT (lf_nexus_client_get_type())

G_DECLARE_FINAL_TYPE(LfNexusClient, lf_nexus_client, LF, NEXUS_CLIENT, GObject)

/**
 * LfNexusClient:
 *
 * A synchronous Nexus Mods API client.  The key goes only to the API
 * (the base URL); download links point at the site's CDN and get no key.
 * Use it from one thread.
 */

/**
 * lf_nexus_client_new:
 * @base_url: the API, e.g. %LF_NEXUS_DEFAULT_URL (no trailing path)
 * @api_key: (nullable): the player's API key
 * @game_domain: the game's domain, "daggerfallunity"
 *
 * Returns: (transfer full): a client
 */
LfNexusClient *
lf_nexus_client_new(
	const gchar *base_url,
	const gchar *api_key,
	const gchar *game_domain
);

/**
 * lf_nexus_client_new_for_config:
 * @config: the configuration (assets.nexus-url, the key)
 * @catalog: the catalogue (its game domain)
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): a client with the player's key
 *   (lf_nexus_read_api_key()), or %NULL with @error
 */
LfNexusClient *
lf_nexus_client_new_for_config(
	LfConfig        *config,
	LfAssetCatalog  *catalog,
	GError         **error
);

/**
 * lf_nexus_client_validate:
 * @self: an #LfNexusClient
 * @premium: (out) (optional): whether the account is premium
 * @user_name: (out) (optional) (transfer full) (nullable): the account name
 * @error: return location for a #GError
 *
 * GET /v1/users/validate.json.
 *
 * Returns: %TRUE when the key is accepted
 */
gboolean
lf_nexus_client_validate(
	LfNexusClient  *self,
	gboolean       *premium,
	gchar         **user_name,
	GError        **error
);

/**
 * lf_nexus_client_list_files:
 * @self: an #LfNexusClient
 * @nexus_mod: a mod number
 * @error: return location for a #GError
 *
 * GET /v1/games/DOMAIN/mods/MOD/files.json.
 *
 * Returns: (transfer full) (element-type LfNexusFile) (nullable): the
 *   files, or %NULL with @error
 */
GPtrArray *
lf_nexus_client_list_files(
	LfNexusClient  *self,
	guint           nexus_mod,
	GError        **error
);

/**
 * lf_nexus_client_get_download_link:
 * @self: an #LfNexusClient
 * @nexus_mod: a mod number
 * @file_id: a file id
 * @key: (nullable): an nxm:// link's key (free accounts), %NULL for premium
 * @expires: the nxm:// link's expiry, used with @key
 * @error: return location for a #GError
 *
 * GET /v1/games/DOMAIN/mods/MOD/files/FILE/download_link.json, the
 * first link's URI.  A refusal (HTTP 403) is %LF_ERROR_NOT_ALLOWED.
 *
 * Returns: (transfer full) (nullable): the URI, or %NULL with @error
 */
gchar *
lf_nexus_client_get_download_link(
	LfNexusClient  *self,
	guint           nexus_mod,
	guint           file_id,
	const gchar    *key,
	gint64          expires,
	GError        **error
);

/**
 * lf_nexus_client_download:
 * @self: an #LfNexusClient
 * @uri: an http or https URI (a download link)
 * @destination: the file to create (must not exist)
 * @max_bytes: the most bytes accepted, 0 for %LF_ASSET_STORE_MAX_BYTES
 * @error: return location for a #GError
 *
 * Streams @uri to @destination; a partial file is removed on failure.
 *
 * Returns: %TRUE when the whole file arrived
 */
gboolean
lf_nexus_client_download(
	LfNexusClient  *self,
	const gchar    *uri,
	const gchar    *destination,
	guint64         max_bytes,
	GError        **error
);

/**
 * lf_nexus_client_fetch_pack:
 * @self: an #LfNexusClient
 * @store: where to install
 * @pack: the pack
 * @premium: whether the account may ask for download links
 * @up_to_date: (out) (optional): %TRUE when the pack was already
 *   installed at the newest file and nothing was downloaded
 * @error: return location for a #GError
 *
 * Lists the pack's files, picks one (lf_nexus_pick_file()), skips it
 * when the installed manifest has the same file id, otherwise (premium)
 * downloads it into <dir>/.download-ID-XXXXXX and installs it.  Without
 * premium nothing is downloaded: %LF_ERROR_NOT_ALLOWED names the files
 * page and the --install-asset way.
 *
 * Returns: (transfer full) (nullable): the installed manifest, or %NULL
 *   with @error
 */
LfAssetManifest *
lf_nexus_client_fetch_pack(
	LfNexusClient  *self,
	LfAssetStore   *store,
	LfAssetPack    *pack,
	gboolean        premium,
	gboolean       *up_to_date,
	GError        **error
);

/**
 * lf_nexus_client_install_nxm:
 * @self: an #LfNexusClient
 * @store: where to install
 * @catalog: the catalogue (the pack of the link's page)
 * @uri: an nxm:// link (lf_nexus_parse_nxm())
 * @pack_id: (nullable): install as this pack instead of the page's
 * @error: return location for a #GError
 *
 * Asks for the link's download URI with its key and expiry (this works
 * for free accounts), downloads and installs it.
 *
 * Returns: (transfer full) (nullable): the installed manifest, or %NULL
 *   with @error
 */
LfAssetManifest *
lf_nexus_client_install_nxm(
	LfNexusClient   *self,
	LfAssetStore    *store,
	LfAssetCatalog  *catalog,
	const gchar     *uri,
	const gchar     *pack_id,
	GError         **error
);

G_END_DECLS

#endif /* LF_NEXUS_CLIENT_H */
