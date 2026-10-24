# packaging/packaging.mk - install-deps, the AppImage, the distroboxes and
# the container images (tooling lane)
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Included by the Makefile.  Nothing here builds in the checkout: the
# AppImage, the images and the boxes build a sources-only copy
# (packaging/export-sources.sh) under build/, inside podman containers or
# distroboxes; the host only downloads the pinned AppImage tools into
# build/cache.  docs/packaging/ explains each target.

.PHONY: install-deps regen-deps appimage appimage-tools appimage-builder test-appimage \
	distrobox build-container push-container

# --- install-deps: packaging/deps.yaml through install-deps.sh ---------------

INSTALL_DEPS_ARGS ?=

install-deps:
	@$(CURDIR)/packaging/install-deps.sh $(INSTALL_DEPS_ARGS)

# README.org and docs/building.org carry the package table between their
# "# BEGIN deps.yaml" / "# END deps.yaml" lines; tests/test-packaging.c
# fails when they drift from deps.yaml.
regen-deps:
	@echo "  REGEN   README.org docs/building.org (packaging/deps.yaml)"
	@$(CURDIR)/packaging/install-deps.sh --write-org README.org --write-org docs/building.org

# --- the AppImage ------------------------------------------------------------

# appimagetool and the type 2 runtime, pinned by version and SHA-256 (the
# checksums were taken when they were pinned; a changed upstream file
# fails the download instead of being used).  Fetched into the build
# cache, never assumed installed.
APPIMAGE_ARCH ?= $(shell uname -m)
APPIMAGETOOL_VERSION := 1.9.1
APPIMAGE_RUNTIME_VERSION := 20251108
APPIMAGETOOL_SHA256_x86_64 := ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
APPIMAGETOOL_SHA256_aarch64 := f0837e7448a0c1e4e650a93bb3e85802546e60654ef287576f46c71c126a9158
APPIMAGE_RUNTIME_SHA256_x86_64 := 2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d
APPIMAGE_RUNTIME_SHA256_aarch64 := 00cbdfcf917cc6c0ff6d3347d59e0ca1f7f45a6df1a428a0d6d8a78664d87444
APPIMAGE_CACHE := $(BUILDDIR)/cache/appimage
APPIMAGE_TOOLS := $(APPIMAGE_CACHE)/$(APPIMAGETOOL_VERSION)-$(APPIMAGE_RUNTIME_VERSION)
APPIMAGE_DIR := $(BUILDDIR)/appimage
APPIMAGE_FILE ?= $(APPIMAGE_DIR)/librefall-$(VERSION)-$(APPIMAGE_ARCH).AppImage
APPIMAGE_BUILDER := localhost/librefall-appimage-builder:ubuntu$(UBUNTU_VERSION)

# fetch <url> <file> <sha256>: download once, verify every time
define fetch_pinned
	@$(MKDIR_P) $(dir $(2))
	@if [ ! -f $(2) ]; then \
		echo "  FETCH   $(1)"; \
		curl -fsSL --retry 3 -o $(2).part $(1) && mv $(2).part $(2); \
	fi
	@echo "$(3)  $(2)" | sha256sum -c --quiet - || \
		{ echo "checksum mismatch for $(2) (pinned $(3)); removed"; rm -f $(2); exit 1; }
	@chmod +x $(2)
endef

appimage-tools:
	@if [ -z "$(APPIMAGETOOL_SHA256_$(APPIMAGE_ARCH))" ]; then \
		echo "no pinned AppImage tools for $(APPIMAGE_ARCH) (x86_64, aarch64)"; exit 1; fi
	$(call fetch_pinned,https://github.com/AppImage/appimagetool/releases/download/$(APPIMAGETOOL_VERSION)/appimagetool-$(APPIMAGE_ARCH).AppImage,$(APPIMAGE_TOOLS)/appimagetool-$(APPIMAGE_ARCH).AppImage,$(APPIMAGETOOL_SHA256_$(APPIMAGE_ARCH)))
	$(call fetch_pinned,https://github.com/AppImage/type2-runtime/releases/download/$(APPIMAGE_RUNTIME_VERSION)/runtime-$(APPIMAGE_ARCH),$(APPIMAGE_TOOLS)/runtime-$(APPIMAGE_ARCH),$(APPIMAGE_RUNTIME_SHA256_$(APPIMAGE_ARCH)))

# the build environment: Ubuntu with deps.yaml's packages (podman caches it)
appimage-builder:
	@echo "  IMAGE   $(APPIMAGE_BUILDER)"
	@$(PODMAN) build --build-arg UBUNTU_VERSION=$(UBUNTU_VERSION) \
		--cpu-period 100000 --cpu-quota $$(( $(PACKAGING_JOBS) * 100000 )) \
		-t $(APPIMAGE_BUILDER) -f packaging/appimage/Containerfile packaging

# /tmp inside this container disappeared during release job 6157 (gcc
# ENOENT, then this recipe's 127).  An executable tmpfs cannot be
# unlinked; build-appimage.sh points TMPDIR at the source volume and
# sets GI_SCANNER_DISABLE_CACHE (job 6173: the scanner cache cannot move
# from that volume onto the container root).
#
# Job 6180 (v0.24.14) printed appimagetool's Success, wrote the .sha256
# and the done line, then this recipe returned 127 with no podman error.
# The script writes appimage.ok on the output volume only after that
# pack.  The stamp is removed first, so a podman that never starts
# cannot reuse one.  A stamp means the script finished; without it the
# recipe keeps podman's status.
appimage: appimage-tools appimage-builder
	@echo "  EXPORT  $(APPIMAGE_DIR)/src"
	@$(CURDIR)/packaging/export-sources.sh --libregnum $(LIBREGNUM_DIR) $(APPIMAGE_DIR)/src
	@$(MKDIR_P) $(APPIMAGE_DIR)
	@echo "  APPIMAGE $(APPIMAGE_FILE)"
	@rm -f $(APPIMAGE_DIR)/appimage.ok
	@rc=0; $(PODMAN) run --rm --cpus=$(PACKAGING_JOBS) \
		--tmpfs /tmp:rw,exec,nosuid,nodev,size=1g,mode=1777 \
		--tmpfs /var/tmp:rw,exec,nosuid,nodev,size=1g,mode=1777 \
		-v $(abspath $(APPIMAGE_DIR)/src):/build/src:Z \
		-v $(abspath $(APPIMAGE_DIR)):/out:z \
		-v $(abspath $(APPIMAGE_TOOLS)):/tools:ro,Z \
		$(APPIMAGE_BUILDER) bash /build/src/packaging/appimage/build-appimage.sh \
		--src /build/src --out /out --tools /tools --jobs $(PACKAGING_JOBS) \
		|| rc=$$?; \
	if [ -s $(APPIMAGE_DIR)/appimage.ok ]; then \
		if [ "$$rc" -ne 0 ]; then \
			echo "  APPIMAGE podman exited $$rc after a finished pack"; \
		fi; \
		exit 0; \
	fi; \
	exit $$rc

test-appimage:
	@$(CURDIR)/packaging/appimage/test-appimage.sh $(APPIMAGE_FILE)

# --- distrobox ---------------------------------------------------------------

DISTRO ?= fedora
DISTROBOX_ARGS ?=

distrobox:
	@FEDORA_VERSION=$(FEDORA_VERSION) UBUNTU_VERSION=$(UBUNTU_VERSION) \
		$(CURDIR)/packaging/distrobox.sh $(DISTRO) --libregnum $(LIBREGNUM_DIR) $(DISTROBOX_ARGS)

# --- container images ----------------------------------------------------------

# Two images from one Containerfile: the game and (once tools/librefall-
# server.c exists, M16) the server.  Tagged with the version and the
# version plus its Fedora base; never "latest" (docs/packaging/containers.org).
CONTAINER_SRC := $(BUILDDIR)/container/src
GAME_IMAGE := $(CONTAINER_REGISTRY)/librefall
SERVER_IMAGE := $(CONTAINER_REGISTRY)/librefall-server
CONTAINER_TAGS := $(VERSION) $(VERSION)-fedora$(FEDORA_VERSION)
HAS_SERVER := $(if $(wildcard tools/librefall-server.c),1,0)

build-container:
	@echo "  EXPORT  $(CONTAINER_SRC)"
	@$(CURDIR)/packaging/export-sources.sh --libregnum $(LIBREGNUM_DIR) $(CONTAINER_SRC)
	@echo "  IMAGE   $(GAME_IMAGE):{$(subst $(space),$(comma),$(CONTAINER_TAGS))}"
	@$(PODMAN) build --build-arg FEDORA_VERSION=$(FEDORA_VERSION) \
		--build-arg JOBS=$(PACKAGING_JOBS) --cpu-period 100000 --cpu-quota $$(( $(PACKAGING_JOBS) * 100000 )) \
		--target game $(foreach t,$(CONTAINER_TAGS),-t $(GAME_IMAGE):$(t)) \
		-f $(CONTAINER_SRC)/Containerfile $(CONTAINER_SRC)
ifeq ($(HAS_SERVER),1)
	@echo "  IMAGE   $(SERVER_IMAGE):{$(subst $(space),$(comma),$(CONTAINER_TAGS))}"
	@$(PODMAN) build --build-arg FEDORA_VERSION=$(FEDORA_VERSION) \
		--build-arg JOBS=$(PACKAGING_JOBS) --cpu-period 100000 --cpu-quota $$(( $(PACKAGING_JOBS) * 100000 )) \
		--target server $(foreach t,$(CONTAINER_TAGS),-t $(SERVER_IMAGE):$(t)) \
		-f $(CONTAINER_SRC)/Containerfile $(CONTAINER_SRC)
else
	@echo "  SKIP    $(SERVER_IMAGE): no tools/librefall-server.c on this branch (M16)"
endif

# Pushes what build-container tagged.  Needs the user's registry login
# (podman login quay.io); it never logs in itself.
push-container:
	@$(PODMAN) login --get-login $(firstword $(subst /, ,$(CONTAINER_REGISTRY))) >/dev/null 2>&1 || \
		{ echo "not logged in to $(firstword $(subst /, ,$(CONTAINER_REGISTRY))): run podman login first"; exit 1; }
	@for t in $(CONTAINER_TAGS); do \
		echo "  PUSH    $(GAME_IMAGE):$$t"; $(PODMAN) push $(GAME_IMAGE):$$t || exit 1; \
	done
ifeq ($(HAS_SERVER),1)
	@for t in $(CONTAINER_TAGS); do \
		echo "  PUSH    $(SERVER_IMAGE):$$t"; $(PODMAN) push $(SERVER_IMAGE):$$t || exit 1; \
	done
endif

comma := ,
empty :=
space := $(empty) $(empty)
