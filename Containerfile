# Containerfile - librefall and librefall-server container images
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# One multi-stage build (podman, never docker; `make build-container`):
#
#   build   Fedora with packaging/deps.yaml's packages builds libregnum,
#           liblibrefall, the binaries and the typelibs, and stages two
#           installs: the game's and the server's;
#   game    Fedora with only the run-time libraries the staged binaries
#           link (found with ldd and rpm, so the list cannot go stale)
#           plus the scripting runtimes, running librefall as a normal
#           user;
#   server  the same for librefall-server (M16), as the user `librefall',
#           exposing its port, sandboxed (--sandbox).
#
# Neither image contains game data: mount your Daggerfall data at run time
# (docs/packaging/containers.org):
#
#   podman run --rm -it --security-opt label=disable -v ~/games/DAGGER:/data/dagger:ro \
#       quay.io/zachpodbielniak/librefall:VERSION --no-window --new-game
#
# FEDORA_VERSION comes from config.mk (FEDORA_VERSION, --build-arg).
# The build context is a sources-only copy (packaging/export-sources.sh),
# so no host build output reaches the image.

ARG FEDORA_VERSION=44

# ==========================================================================
# build
# ==========================================================================

FROM registry.fedoraproject.org/fedora:${FEDORA_VERSION} AS build

ARG JOBS=4
ARG BUILD_GROUPS=toolchain,glib,introspection,graphics,wayland,engine,tls,audio,runtime,scripting-lua,scripting-gi,dfmod,photo-export,vr

COPY packaging/install-deps.sh packaging/deps.yaml /opt/librefall-packaging/
RUN /opt/librefall-packaging/install-deps.sh --yes --distro fedora --groups "${BUILD_GROUPS}" \
	&& dnf install -y rpm-build findutils file \
	&& dnf clean all

COPY . /src
WORKDIR /src

# Compiler temps stay on the source tree.  gcc aborts when /tmp is missing
# (mkstemps ENOENT).  Release job 6157 hit that in the AppImage container;
# this stage compiles the same way.
RUN mkdir -p /src/build/tmp \
	&& chmod 1777 /src/build/tmp \
	&& TMPDIR=/src/build/tmp TMP=/src/build/tmp TEMP=/src/build/tmp \
		make -j"${JOBS}" all PREFIX=/usr LIBDIR=/usr/lib64

# the game's install: librefall and libregnum
RUN make install PREFIX=/usr LIBDIR=/usr/lib64 DESTDIR=/stage/game \
	&& make -C deps/libregnum install PREFIX=/usr LIBDIR=/usr/lib64 DESTDIR=/stage/game \
		DEBUG=0 SANITIZE=0 STEAM=0 CAD=0 MCP=0 BUILD_GIR=1 BUILD_EXAMPLES=0 BUILD_TESTS=0 \
	&& rm -rf /stage/game/usr/include /stage/game/usr/lib64/pkgconfig /stage/game/usr/share/gir-1.0 \
	&& rm -f /stage/game/usr/lib64/*.a /stage/game/usr/bin/lrgldr /stage/game/usr/bin/lf-l10n-scan

# the server's install: the libraries and librefall-server, when this
# branch has one (M16); the game's otherwise unused
RUN mkdir -p /stage/server/usr/bin /stage/server/usr/lib64 \
	&& cp -a /stage/game/usr/lib64/. /stage/server/usr/lib64/ \
	&& mkdir -p /stage/server/usr/share \
	&& cp -a /stage/game/usr/share/librefall /stage/server/usr/share/ \
	&& if [ -x build/release/librefall-server ]; then \
		install -m 0755 build/release/librefall-server /stage/server/usr/bin/; \
	fi

# the run-time packages: every library the staged ELF files link, by the
# package that owns it
RUN for stage in game server; do \
		find /stage/${stage} -type f \( -perm -u+x -o -name '*.so*' \) -print0 \
			| xargs -0 file -0 | awk -F'\0' '$2 ~ /ELF/ { print $1 }' \
			| xargs -r ldd 2>/dev/null | awk '/=> \// { print $3 }' | sort -u \
			| grep -v '^/stage/' \
			| xargs -r rpm -qf --qf '%{NAME}\n' 2>/dev/null | grep -v 'not owned' \
			| sort -u > /stage/${stage}.packages; \
		echo "${stage}: $(tr '\n' ' ' < /stage/${stage}.packages)"; \
	done

# ==========================================================================
# game
# ==========================================================================

FROM registry.fedoraproject.org/fedora:${FEDORA_VERSION} AS game

# what ldd cannot see: the scripting runtimes' modules (PyGObject, Gjs's
# GI typelibs), GL drivers, TLS for GIO, the SoundFont for music
ARG RUNTIME_EXTRA="python3-gobject gjs gobject-introspection mesa-dri-drivers glib-networking fluid-soundfont-gm"

COPY --from=build /stage/game.packages /tmp/game.packages
RUN dnf install -y $(cat /tmp/game.packages) ${RUNTIME_EXTRA} \
	&& dnf clean all && rm -f /tmp/game.packages
COPY --from=build /stage/game/ /
RUN ldconfig \
	&& useradd --create-home --uid 1000 player \
	&& mkdir -p /data/dagger && chown player:player /data/dagger

USER player
WORKDIR /home/player
# the Daggerfall data is mounted here (never part of the image)
ENV LIBREFALL_ARENA2=/data/dagger/ARENA2
VOLUME ["/data/dagger", "/home/player/.local/share/librefall"]
ENTRYPOINT ["/usr/bin/librefall"]
CMD ["--help"]

# ==========================================================================
# server
# ==========================================================================

FROM registry.fedoraproject.org/fedora:${FEDORA_VERSION} AS server

COPY --from=build /stage/server.packages /tmp/server.packages
RUN dnf install -y $(cat /tmp/server.packages) glib-networking \
	&& dnf clean all && rm -f /tmp/server.packages
COPY --from=build /stage/server/ /
# an image of a branch without librefall-server must not be published
RUN test -x /usr/bin/librefall-server \
	&& ldconfig \
	&& useradd --system --create-home --home-dir /var/lib/librefall-server librefall \
	&& mkdir -p /data/dagger

USER librefall
WORKDIR /var/lib/librefall-server
ENV LIBREFALL_ARENA2=/data/dagger/ARENA2
# the server's state (store, certificate, configuration) and the data
VOLUME ["/var/lib/librefall-server", "/data/dagger"]
EXPOSE 7710/tcp
ENTRYPOINT ["/usr/bin/librefall-server"]
# sandboxed once it listens (M16 integration; docs/sandbox/sandbox.org "The
# server"): only port 7710 binds, only the store's directory
# (~/.local/share/librefall-server) is writable, the configuration
# (~/.config/librefall-server/server.yaml) and mods-dir stay readable, no
# programs.  Standard input is no console in a container.
CMD ["--sandbox", "--no-console", "--port", "7710"]
