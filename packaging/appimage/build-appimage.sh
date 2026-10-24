#!/bin/bash
# packaging/appimage/build-appimage.sh - build the AppImage (in its container)
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU Affero General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU Affero General Public License for more details.
#
# You should have received a copy of the GNU Affero General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
#
# Runs inside the container `make appimage` builds from
# packaging/appimage/Containerfile, on a sources-only copy of the
# checkout (packaging/export-sources.sh):
#
#   1. a release build with PREFIX=/usr (libregnum, liblibrefall, the
#      binaries, the typelibs); compiler temps go to build/tmp on the
#      source volume (TMPDIR), not the image's /tmp, and g-ir-scanner's
#      cache is disabled (it cannot be renamed onto the container root);
#   2. `make install` of librefall and libregnum into an AppDir;
#   3. every library ldd finds is bundled, except the host's own
#      (excludelist: glibc, GPU drivers, display and sound stacks);
#   4. RUNPATHs set to $ORIGIN, the headers and a relocatable .pc for
#      crispy C mods, AppRun, the .desktop file and the icon;
#   5. appimagetool (pinned, checksummed by the Makefile) packs it with
#      the pinned type 2 runtime, and a .sha256 is written beside it.
#
# Never game data: only data/ (default configuration, tables, example
# mods), which `make install-data` installs.

set -euo pipefail

# a CDPATH in the environment makes `cd DIR` print DIR, which breaks
# every $(cd DIR && pwd) below
unset CDPATH

SRC=""
OUT=""
TOOLS=""
JOBS="$(nproc)"
ARCH="$(uname -m)"

usage () {
	cat <<'EOF'
Usage: build-appimage.sh --src DIR --out DIR --tools DIR [--jobs N]

Build librefall-<version>-<arch>.AppImage from the sources in DIR (a copy
made by packaging/export-sources.sh) into the output directory, with
appimagetool and the type 2 runtime from the tools directory.  Meant to
run inside the container of packaging/appimage/Containerfile; `make
appimage` does all of it.

Options:
  --src DIR     the sources (built in place)
  --out DIR     where the AppImage and its .sha256 go
  --tools DIR   appimagetool-<arch>.AppImage and runtime-<arch>
  --jobs N      build parallelism (default: every core)
  -h, --help    Show this help
  --license     Show the license

Examples:
  build-appimage.sh --src /build/src --out /out --tools /tools --jobs 4
  make appimage
EOF
}

die () {
	echo "build-appimage: $*" >&2
	exit 1
}

log () {
	echo "==> [appimage] $*"
}

# prepare_compiler_tmp
#
# The gcc driver creates the assembler file with mkstemps and passes it
# to cc1.  With TMPDIR unset that directory is /tmp, and mkstemps returns
# ENOENT when /tmp is gone
# ("Cannot create temporary file in /tmp/: No such file or directory"),
# then cc1 aborts.  Release job 6157 hit that mid-compile, after minutes
# of object files had already been written, and the outer make then
# reported 127 from the podman run.  Temps go on the bind-mounted source
# tree, which the compile is already writing.  /tmp and /var/tmp are
# recreated for appimagetool; `make appimage` also mounts both as an
# executable tmpfs, so those directories cannot be unlinked.
#
# g-ir-scanner pickles its include cache with tempfile, which follows
# TMPDIR onto the bind-mounted source tree, then shutil.move's that file
# to ~/.cache/g-ir-scanner on the container root.  os.rename returns
# EXDEV.  Ubuntu 24.04's shutil then copies and raises FileNotFoundError,
# and cachestore only ignores EACCES, so the GIR target aborts.  Release
# job 6173 died that way on Libregnum-1.gir (the outer make reported
# 127).  GI_SCANNER_DISABLE_CACHE makes CacheStore skip the cache.  A
# one-shot image build does not read it back.
prepare_compiler_tmp () {
	local tmp="${SRC}/build/tmp"

	mkdir -p -- "${tmp}" /tmp /var/tmp
	chmod 1777 "${tmp}" /tmp /var/tmp
	export TMPDIR="${tmp}"
	export TMP="${tmp}"
	export TEMP="${tmp}"
	export GI_SCANNER_DISABLE_CACHE=1
}

# is_excluded <library file name>
#
# True when the excludelist names the library (the host provides it).
is_excluded () {
	local name="${1}"
	local pattern

	while IFS= read -r pattern
	do
		[[ -z "${pattern}" || "${pattern}" == \#* ]] && continue
		if [[ "${name}" =~ ${pattern} ]]
		then
			return 0
		fi
	done < "${SRC}/packaging/appimage/excludelist"
	return 1
}

# bundle_libraries <appdir>
#
# Copies every shared library the ELF files in the AppDir need (ldd,
# repeated until nothing new appears) into usr/lib, except the excluded.
bundle_libraries () {
	local appdir="${1}"
	local changed=1
	local file lib name

	while [[ "${changed}" -eq 1 ]]
	do
		changed=0
		while IFS= read -r -d '' file
		do
			file -b "${file}" | grep -q '^ELF' || continue
			while IFS= read -r lib
			do
				name="$(basename -- "${lib}")"
				if is_excluded "${name}" || [[ -e "${appdir}/usr/lib/${name}" ]]
				then
					continue
				fi
				cp -L -- "${lib}" "${appdir}/usr/lib/${name}"
				chmod 0755 "${appdir}/usr/lib/${name}"
				echo "    bundled ${name}"
				changed=1
			done < <(LD_LIBRARY_PATH="${appdir}/usr/lib" ldd "${file}" 2>/dev/null \
				| awk '/=> \// { print $3 }')
		done < <(find "${appdir}/usr/bin" "${appdir}/usr/lib" -type f -print0)
	done
}

# set_runpaths <appdir>
#
# The binaries look in ../lib, the libraries beside themselves.
set_runpaths () {
	local appdir="${1}"
	local file

	while IFS= read -r -d '' file
	do
		file -b "${file}" | grep -q '^ELF' || continue
		case "${file}" in
			"${appdir}/usr/bin/"*)  patchelf --set-rpath "\$ORIGIN/../lib" "${file}" ;;
			"${appdir}/usr/lib/gio/"*) patchelf --set-rpath "\$ORIGIN/../.." "${file}" ;;
			*)                      patchelf --set-rpath "\$ORIGIN" "${file}" ;;
		esac
	done < <(find "${appdir}/usr/bin" "${appdir}/usr/lib" -type f -print0)
}

# install_headers <appdir>
#
# libregnum's installed headers include the vendored engines' headers;
# crispy C mods compiled from the AppImage need all of them.
install_headers () {
	local appdir="${1}"
	local inc="${appdir}/usr/include"
	local lrg="${SRC}/deps/libregnum"
	local dir

	for dir in graylib/src graylib/deps/raylib/src yaml-glib/src crispy/src
	do
		mkdir -p "${inc}/librefall-deps/${dir}"
		( cd "${lrg}/deps/${dir}" && find . -name '*.h' -print0 \
			| xargs -0 -I{} cp --parents {} "${inc}/librefall-deps/${dir}/" )
	done
}

# write_pc <appdir> <version>
#
# A librefall-1.pc that needs nothing outside the AppImage but the host's
# GLib headers: every path is relative to the .pc (${pcfiledir}).
write_pc () {
	local appdir="${1}"
	local version="${2}"

	mkdir -p "${appdir}/usr/lib/pkgconfig"
	rm -f "${appdir}"/usr/lib/pkgconfig/*.pc
	cat > "${appdir}/usr/lib/pkgconfig/librefall-1.pc" <<EOF
# librefall-1.pc from the AppImage: relative to wherever it is mounted
prefix=\${pcfiledir}/../..
libdir=\${prefix}/lib
includedir=\${prefix}/include
depsdir=\${includedir}/librefall-deps

Name: librefall
Description: Native GLib/GObject Daggerfall engine built on libregnum (AppImage)
Version: ${version}
Requires: glib-2.0 gobject-2.0 gio-2.0 gmodule-2.0 json-glib-1.0
Libs: -L\${libdir} -llibrefall -llibregnum
Cflags: -I\${includedir} -I\${includedir}/librefall -isystem \${includedir}/libregnum -isystem \${depsdir}/graylib/src -isystem \${depsdir}/graylib/deps/raylib/src -isystem \${depsdir}/yaml-glib/src -isystem \${depsdir}/crispy/src
EOF
}

main () {
	local version appdir out_file
	local -a lrg_flags

	while [[ $# -gt 0 ]]
	do
		case "${1}" in
			-h|--help)  usage; exit 0 ;;
			--license)  sed -n '4,18p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
			--src)      SRC="${2:?}"; shift ;;
			--out)      OUT="${2:?}"; shift ;;
			--tools)    TOOLS="${2:?}"; shift ;;
			--jobs)     JOBS="${2:?}"; shift ;;
			*)          usage >&2; die "unknown option '${1}'" ;;
		esac
		shift
	done
	[[ -n "${SRC}" && -n "${OUT}" && -n "${TOOLS}" ]] || { usage >&2; exit 1; }
	[[ -x "${TOOLS}/appimagetool-${ARCH}.AppImage" ]] || die "no ${TOOLS}/appimagetool-${ARCH}.AppImage"
	[[ -f "${TOOLS}/runtime-${ARCH}" ]] || die "no ${TOOLS}/runtime-${ARCH}"

	cd -- "${SRC}"
	version="$(make -s --no-print-directory show-config 2>/dev/null | awk 'NR == 1 { print $2 }')"
	[[ -n "${version}" ]] || die "cannot read the version"
	appdir="${SRC}/build/AppDir"
	out_file="${OUT}/librefall-${version}-${ARCH}.AppImage"
	prepare_compiler_tmp

	# --- 1. the release build ---
	log "building librefall ${version} (make -j${JOBS})"
	make -j"${JOBS}" all PREFIX=/usr LIBDIR=/usr/lib

	# --- 2. install into a fresh AppDir ---
	log "installing into the AppDir"
	rm -rf -- "${appdir}"
	mkdir -p "${appdir}/usr/lib"
	make install PREFIX=/usr LIBDIR=/usr/lib DESTDIR="${appdir}"
	lrg_flags=(DEBUG=0 SANITIZE=0 STEAM=0 CAD=0 MCP=0 BUILD_GIR=1 BUILD_EXAMPLES=0 BUILD_TESTS=0)
	make -C deps/libregnum install PREFIX=/usr LIBDIR=/usr/lib DESTDIR="${appdir}" "${lrg_flags[@]}"
	# development leftovers the AppImage does not need
	rm -f -- "${appdir}"/usr/lib/*.a "${appdir}/usr/bin/lrgldr" "${appdir}/usr/bin/lf-l10n-scan"
	rm -rf -- "${appdir}/usr/share/gir-1.0"
	# the GLib typelibs the bundled ones import
	mkdir -p "${appdir}/usr/lib/girepository-1.0" "${appdir}/usr/lib/gio/modules"
	cp -L /usr/lib/*/girepository-1.0/{GLib,GObject,Gio,GModule}-2.0.typelib \
		"${appdir}/usr/lib/girepository-1.0/" 2>/dev/null || true

	# --- 3. the libraries ---
	log "bundling libraries"
	bundle_libraries "${appdir}"

	# --- 4. RUNPATHs, headers, .pc, the entry point ---
	log "RUNPATHs, headers, pkg-config, AppRun"
	set_runpaths "${appdir}"
	install_headers "${appdir}"
	write_pc "${appdir}" "${version}"
	install -m 0755 packaging/appimage/AppRun "${appdir}/AppRun"
	install -m 0644 data/desktop/librefall.desktop "${appdir}/librefall.desktop"
	install -m 0644 data/desktop/librefall.svg "${appdir}/librefall.svg"
	ln -sf librefall.svg "${appdir}/.DirIcon"
	install -D -m 0644 LICENSE "${appdir}/usr/share/licenses/librefall/LICENSE"

	# --- 5. pack ---
	# appimagetool still wants /tmp, which may be gone after the compile
	prepare_compiler_tmp
	log "packing ${out_file}"
	mkdir -p "${OUT}"
	rm -f -- "${out_file}" "${out_file}.sha256"
	export ARCH
	APPIMAGE_EXTRACT_AND_RUN=1 VERSION="${version}" \
		"${TOOLS}/appimagetool-${ARCH}.AppImage" --no-appstream \
		--runtime-file "${TOOLS}/runtime-${ARCH}" "${appdir}" "${out_file}"
	( cd -- "${OUT}" && sha256sum "$(basename -- "${out_file}")" > "$(basename -- "${out_file}").sha256" )
	log "done: ${out_file} ($(du -h "${out_file}" | cut -f1))"
	# Job 6180 reached this line and the outer podman recipe still
	# returned 127.  The stamp is on the output volume (the host's
	# build/appimage), and only a script that got through the checksum
	# writes it.  exit 0 is the script's status once that is true.
	printf '%s\n' "${out_file}" > "${OUT}/appimage.ok"
	exit 0
}

main "$@"
