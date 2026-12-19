# config.mk - librefall build configuration
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Every tunable build option lives here.  Override on the command line:
#   make DEBUG=1
#   make ASAN=1 DEBUG=1
#   make BUILD_GIR=0

# =============================================================================
# Project root (so sub-makes and tests resolve paths identically)
# =============================================================================

CONFIG_MK_PATH := $(dir $(lastword $(MAKEFILE_LIST)))
PROJECT_ROOT := $(realpath $(CONFIG_MK_PATH))

# =============================================================================
# Version (single source of truth; feeds lf-version.h and the .pc file)
# =============================================================================

VERSION_MAJOR := 0
VERSION_MINOR := 25
VERSION_MICRO := 5
VERSION := $(VERSION_MAJOR).$(VERSION_MINOR).$(VERSION_MICRO)
API_VERSION := 1
SO_VERSION := 0

# =============================================================================
# Installation directories
# =============================================================================

PREFIX ?= /usr/local
EXEC_PREFIX ?= $(PREFIX)
BINDIR ?= $(EXEC_PREFIX)/bin
ifeq ($(shell test -d /usr/lib64 && echo yes),yes)
LIBDIR ?= $(EXEC_PREFIX)/lib64
else
LIBDIR ?= $(EXEC_PREFIX)/lib
endif
INCLUDEDIR ?= $(PREFIX)/include
DATADIR ?= $(PREFIX)/share
SYSCONFDIR ?= /etc
GIRDIR ?= $(DATADIR)/gir-1.0
TYPELIBDIR ?= $(LIBDIR)/girepository-1.0
PKGCONFIGDIR ?= $(LIBDIR)/pkgconfig

# =============================================================================
# Build switches
# =============================================================================

# 0 = release (-O2), 1 = debug (-g3 -O0)
DEBUG ?= 0

# AddressSanitizer / UBSan (only honoured with DEBUG=1)
ASAN ?= 0
UBSAN ?= 0

# GObject Introspection data (Librefall-1.gir / .typelib)
BUILD_GIR ?= 1

# =============================================================================
# Packaging (tooling lane: packaging/packaging.mk, docs/packaging/)
# =============================================================================

# The Fedora release the container images (Containerfile) and the default
# distrobox are built on; one place to change it, passed as --build-arg.
FEDORA_VERSION ?= 44
# The Ubuntu release the AppImage is built on: its glibc is the oldest the
# AppImage runs with (24.04: glibc 2.39).
UBUNTU_VERSION ?= 24.04
# Where `make build-container` tags and `make push-container` pushes.
CONTAINER_REGISTRY ?= quay.io/zachpodbielniak
# CPUs a container build may use (podman --cpus / --cpuset-cpus, make -j).
PACKAGING_JOBS ?= 4
PODMAN ?= podman

# =============================================================================
# Tools
# =============================================================================

CC := gcc
AR := ar
PKG_CONFIG ?= pkg-config
INSTALL ?= install
INSTALL_DATA ?= $(INSTALL) -m 644
INSTALL_PROGRAM ?= $(INSTALL) -m 755
MKDIR_P ?= mkdir -p
SED ?= sed
GIR_SCANNER ?= g-ir-scanner
GIR_COMPILER ?= g-ir-compiler

# =============================================================================
# Build directories
# =============================================================================

# Sanitized builds (DEBUG=1 with ASAN=1 and/or UBSAN=1) get their own
# directory here and in libregnum (SANITIZE=1, build/sanitize): neither
# make rebuilds objects when flags change, so sharing build/debug would
# mix instrumented and plain objects.
SANITIZED := 0
ifeq ($(DEBUG),1)
ifneq ($(ASAN)$(UBSAN),00)
SANITIZED := 1
endif
endif

ifeq ($(SANITIZED),1)
BUILD_TYPE := sanitize
else ifeq ($(DEBUG),1)
BUILD_TYPE := debug
else
BUILD_TYPE := release
endif

BUILDDIR := build
OUTDIR := $(BUILDDIR)/$(BUILD_TYPE)
OBJDIR := $(OUTDIR)/obj
GIROUTDIR := $(OUTDIR)/gir
DEV_INCLUDE_DIR := $(PROJECT_ROOT)/$(BUILDDIR)/include

# =============================================================================
# libregnum (git submodule) and its vendored dependencies
# =============================================================================

LIBREGNUM_DIR ?= $(PROJECT_ROOT)/deps/libregnum

LRG_BUILDDIR := $(LIBREGNUM_DIR)/build/$(BUILD_TYPE)
LRG_LIBDIR := $(LRG_BUILDDIR)/lib
LRG_GIRDIR := $(LRG_BUILDDIR)/gir
GRAYLIB_DIR := $(LIBREGNUM_DIR)/deps/graylib
YAMLGLIB_DIR := $(LIBREGNUM_DIR)/deps/yaml-glib
CRISPY_DIR := $(LIBREGNUM_DIR)/deps/crispy

# M22 (U22.2): mcp-glib, the Model Context Protocol library, is librefall's
# own submodule (deps/mcp-glib).  libregnum vendors a copy too
# (deps/libregnum/deps/mcp-glib) for its opt-in debugging server; only
# ONE copy may be compiled and linked, so librefall's is the canonical one:
# its static archive goes whole into liblibrefall.so (tools and tests take
# the symbols from there), and libregnum's sub-make is handed
# MCP_GLIB_DIR so that, should its MCP=1 ever be turned on, it builds
# against this same checkout instead of its own (the cmacs arrangement).
# See docs/building.org "One copy of mcp-glib".
MCP_GLIB_DIR ?= $(PROJECT_ROOT)/deps/mcp-glib
MCP_GLIB_LIB := $(MCP_GLIB_DIR)/build/libmcp-glib-1.0.a
MCP_CFLAGS := -isystem $(MCP_GLIB_DIR)/src

# Flags forwarded to the libregnum sub-make.  Steam/CAD/MCP are not needed
# by librefall, keep them off so the dependency build stays lean (MCP=0:
# librefall serves MCP itself, src/mcp/, on its own mcp-glib).
LRG_MAKE_FLAGS := DEBUG=$(DEBUG) SANITIZE=$(SANITIZED) STEAM=0 CAD=0 MCP=0 \
	MCP_GLIB_DIR=$(MCP_GLIB_DIR) \
	BUILD_GIR=$(BUILD_GIR) BUILD_EXAMPLES=0 BUILD_TESTS=0

# M24: AI, libregnum's decision models (ai-glib: TypeSafe's Jev, a local
# Ollama model) for the brain (src/brain/, docs/brain/).  On when the
# libraries ai-glib builds against are there (Fedora: libsoup3-devel
# json-glib-devel libxml2-devel libdex-devel gstreamer1-devel
# gstreamer1-plugins-base-devel); AI=0 turns it off (`brain start` then
# answers that the build has none).  Passed to the libregnum sub-make and
# defined as LF_HAVE_AI for librefall's own code.
AI ?= $(shell $(PKG_CONFIG) --exists libsoup-3.0 json-glib-1.0 libxml-2.0 libdex-1 gstreamer-1.0 \
	gstreamer-app-1.0 2>/dev/null && echo 1 || echo 0)
LRG_MAKE_FLAGS += AI=$(AI)

# =============================================================================
# pkg-config dependencies
# =============================================================================

DEPS_REQUIRED := glib-2.0 gobject-2.0 gio-2.0 gmodule-2.0 json-glib-1.0 yaml-0.1
# M22 (U22.2): what mcp-glib links (its stdio/socket transports need
# gio-unix, its HTTP and WebSocket ones libsoup and libdex); all three are
# already in packaging/deps.yaml's glib group for libregnum.
DEPS_REQUIRED += gio-unix-2.0 libsoup-3.0 libdex-1

define check_dep
$(if $(shell $(PKG_CONFIG) --exists $(1) && echo yes),,$(error Missing dependency: $(1) (install the Fedora -devel package providing $(1).pc)))
endef

DEP_CFLAGS := $(shell $(PKG_CONFIG) --cflags $(DEPS_REQUIRED) 2>/dev/null)
DEP_LIBS := $(shell $(PKG_CONFIG) --libs $(DEPS_REQUIRED) 2>/dev/null)

# M9 (U9.2): the .dfmod (UnityFS) reader decompresses LZ4 / LZ4HC blocks
# with liblz4 (Fedora: lz4-devel) and LZMA blocks with xz's liblzma
# (Fedora: xz-devel).  Both are optional: without one, bundles using that
# compression fail to open with LF_ERROR_UNSUPPORTED.
HAS_LZ4 := $(shell $(PKG_CONFIG) --exists liblz4 2>/dev/null && echo 1 || echo 0)
HAS_LZMA := $(shell $(PKG_CONFIG) --exists liblzma 2>/dev/null && echo 1 || echo 0)
ifeq ($(HAS_LZ4),1)
DEP_CFLAGS += -DLF_HAS_LZ4=1 $(shell $(PKG_CONFIG) --cflags liblz4)
DEP_LIBS += $(shell $(PKG_CONFIG) --libs liblz4)
endif
ifeq ($(HAS_LZMA),1)
DEP_CFLAGS += -DLF_HAS_LZMA=1 $(shell $(PKG_CONFIG) --cflags liblzma)
DEP_LIBS += $(shell $(PKG_CONFIG) --libs liblzma)
endif

# M16 (U16.1): librefall-server --generate-cert and the online tests make
# self-signed TLS certificates with GnuTLS (Fedora: gnutls-devel; the TLS
# transport itself is GIO's, through glib-networking).  Optional: without
# it --generate-cert fails with LF_ERROR_UNSUPPORTED and the TLS tests
# skip.
HAS_GNUTLS := $(shell $(PKG_CONFIG) --exists gnutls 2>/dev/null && echo 1 || echo 0)
ifeq ($(HAS_GNUTLS),1)
DEP_CFLAGS += -DLF_HAS_GNUTLS=1 $(shell $(PKG_CONFIG) --cflags gnutls)
DEP_LIBS += $(shell $(PKG_CONFIG) --libs gnutls)
endif

# Asset packs (--fetch-assets, --install-asset): the downloaded .7z, .zip
# and .rar archives are unpacked with libarchive (Fedora:
# libarchive-devel).  Optional: without it fetching and installing fail
# with LF_ERROR_UNSUPPORTED naming the package; installed packs still
# load.  HAS_LIBARCHIVE=0 builds without it even when it is installed.
HAS_LIBARCHIVE ?= $(shell $(PKG_CONFIG) --exists libarchive 2>/dev/null && echo 1 || echo 0)
ifeq ($(HAS_LIBARCHIVE),1)
DEP_CFLAGS += -DLF_HAS_LIBARCHIVE=1 $(shell $(PKG_CONFIG) --cflags libarchive)
DEP_LIBS += $(shell $(PKG_CONFIG) --libs libarchive)
endif

# Vorbis AudioClips in .dfmod bundles: FMOD strips their setup header and
# keeps its CRC-32; libvorbis' encoder rebuilds it (Fedora:
# libvorbis-devel).  Optional: without it the header has to be placed in
# dfmod.vorbis-setups by hand.  HAS_VORBISENC=0 builds without it.
HAS_VORBISENC ?= $(shell $(PKG_CONFIG) --exists vorbisenc vorbis ogg 2>/dev/null && echo 1 || echo 0)
ifeq ($(HAS_VORBISENC),1)
DEP_CFLAGS += -DLF_HAS_VORBISENC=1 $(shell $(PKG_CONFIG) --cflags vorbisenc vorbis ogg)
DEP_LIBS += $(shell $(PKG_CONFIG) --libs vorbisenc vorbis ogg)
endif

# Gaps (G10, U21.5): photo mode's JPEG and WebP files are encoded with the
# system's libjpeg (Fedora: libjpeg-turbo-devel) and libwebp (Fedora:
# libwebp-devel); raylib's vendored build has no JPEG encoder.  Optional:
# without one, photo.format jpeg or webp keeps the PNG and says why.
HAS_JPEG := $(shell $(PKG_CONFIG) --exists libjpeg 2>/dev/null && echo 1 || echo 0)
HAS_WEBP := $(shell $(PKG_CONFIG) --exists libwebp 2>/dev/null && echo 1 || echo 0)
ifeq ($(HAS_JPEG),1)
DEP_CFLAGS += -DLF_HAS_JPEG=1 $(shell $(PKG_CONFIG) --cflags libjpeg)
DEP_LIBS += $(shell $(PKG_CONFIG) --libs libjpeg)
endif
ifeq ($(HAS_WEBP),1)
DEP_CFLAGS += -DLF_HAS_WEBP=1 $(shell $(PKG_CONFIG) --cflags libwebp)
DEP_LIBS += $(shell $(PKG_CONFIG) --libs libwebp)
endif

# =============================================================================
# libregnum scripting backends
# =============================================================================

# libregnum compiles a scripting backend in only when its runtime is found,
# and guards the backend headers in <libregnum.h> with LRG_HAS_* defines.
# These probes mirror libregnum's config.mk (same pkg-config modules, same
# GI gating, BUILD_GIR is forwarded to the sub-make) so librefall sees the
# same set.  The mod host still asks LrgScriptingManager at runtime, which
# is the authority on what the linked libregnum actually provides.
probe = $(shell $(PKG_CONFIG) --exists $(1) 2>/dev/null && echo 1 || echo 0)

HAS_LUAJIT := $(call probe,luajit)
HAS_GI := 0
ifeq ($(BUILD_GIR),1)
HAS_GI := $(call probe,girepository-2.0)
endif
# Python (PyGObject bridge) and Gjs both build on the GI runtime
HAS_PYTHON := 0
HAS_GJS := 0
ifeq ($(HAS_GI),1)
HAS_PYTHON := $(call probe,python3-embed)
HAS_GJS := $(call probe,gjs-1.0)
endif
HAS_CRISPY := $(if $(wildcard $(CRISPY_DIR)/src/crispy.h),1,0)

LRG_FEATURE_CFLAGS :=
LRG_FEATURE_LIBS :=
ifeq ($(HAS_LUAJIT),1)
LRG_FEATURE_CFLAGS += -DLRG_HAS_LUAJIT=1
endif
ifeq ($(HAS_PYTHON),1)
LRG_FEATURE_CFLAGS += -DLRG_HAS_PYTHON=1
endif
ifeq ($(HAS_GJS),1)
LRG_FEATURE_CFLAGS += -DLRG_HAS_GJS=1
endif
ifeq ($(HAS_CRISPY),1)
LRG_FEATURE_CFLAGS += -DLRG_HAS_CRISPY=1
endif
# lrg-scripting-gi.h includes <girepository/girepository.h>; the script API
# also adds librefall's typelib directory to the default GI repository.
ifeq ($(HAS_GI),1)
LRG_FEATURE_CFLAGS += -DLRG_HAS_GI=1 $(shell $(PKG_CONFIG) --cflags girepository-2.0)
LRG_FEATURE_LIBS += $(shell $(PKG_CONFIG) --libs girepository-2.0)
endif
# M24: the brain asks libregnum's decision layer (lrg-decider.h) only in an
# AI build; without it LfBrain answers "built without decision models".
ifeq ($(AI),1)
LRG_FEATURE_CFLAGS += -DLF_HAVE_AI=1
endif

# =============================================================================
# Compiler flags
# =============================================================================

CSTD := -std=gnu89

WARN_CFLAGS := -Wall -Wextra -Werror
WARN_CFLAGS += -Wformat=2 -Wformat-security
WARN_CFLAGS += -Wstrict-prototypes -Wmissing-prototypes
WARN_CFLAGS += -Wold-style-definition
WARN_CFLAGS += -Wdeclaration-after-statement

ifeq ($(DEBUG),1)
OPT_CFLAGS := -g3 -O0 -DLF_DEBUG=1
else
OPT_CFLAGS := -O2 -DNDEBUG
endif

SAN_FLAGS :=
ifeq ($(DEBUG),1)
ifeq ($(ASAN),1)
SAN_FLAGS += -fsanitize=address -fno-omit-frame-pointer
endif
ifeq ($(UBSAN),1)
SAN_FLAGS += -fsanitize=undefined
endif
endif

# Engine headers are included with -isystem: their warnings are not ours to
# fix from here (libregnum keeps its own zero-warning policy upstream).
LRG_CFLAGS := -isystem $(LIBREGNUM_DIR)/src \
	-isystem $(GRAYLIB_DIR)/src \
	-isystem $(GRAYLIB_DIR)/deps/raylib/src \
	-isystem $(YAMLGLIB_DIR)/src \
	-isystem $(CRISPY_DIR)/src

DEFINE_CFLAGS := -D_GNU_SOURCE \
	-DG_LOG_DOMAIN=\"Librefall\" \
	-DLF_VERSION_STRING_DEF=\"$(VERSION)\" \
	-DLF_SYSCONFDIR=\"$(SYSCONFDIR)\" \
	-DLF_DATADIR=\"$(DATADIR)\" \
	-DLF_DEV_INCLUDE_DIR=\"$(DEV_INCLUDE_DIR)\" \
	-DLF_DEV_PROJECT_DIR=\"$(PROJECT_ROOT)\" \
	-DLF_DEV_LIBREGNUM_DIR=\"$(LIBREGNUM_DIR)\" \
	-DLF_DEV_GIR_DIR=\"$(PROJECT_ROOT)/$(GIROUTDIR)\" \
	-DLF_DEV_LRG_GIR_DIR=\"$(LRG_GIRDIR)\" \
	-DLF_TYPELIBDIR=\"$(TYPELIBDIR)\"

CFLAGS_INC := -I$(PROJECT_ROOT)/src

# -include stdbool.h: libregnum builds with it (see its config.mk). Under
# gnu89 <raylib.h> then declares bool as a one-byte _Bool, as raylib does.
# Without it, <raylib.h> and <rlgl.h> both typedef an int-sized enum bool
# and the build fails.
BASE_CFLAGS := $(CSTD) -include stdbool.h $(WARN_CFLAGS) $(OPT_CFLAGS) $(SAN_FLAGS) \
	$(DEFINE_CFLAGS) $(CFLAGS_INC) $(LRG_CFLAGS) $(MCP_CFLAGS) $(LRG_FEATURE_CFLAGS) $(DEP_CFLAGS)

LIB_CFLAGS := $(BASE_CFLAGS) -fPIC -DLIBREFALL_COMPILATION

# libregnum is linked as a shared library so runtime-compiled C configs and
# crispy mods resolve engine symbols (lrg_*, grl_*, crispy_*) from one copy.
LRG_LIBS := -L$(LRG_LIBDIR) -llibregnum -Wl,-rpath,$(LRG_LIBDIR)

LIB_LDFLAGS := -shared -Wl,-soname,liblibrefall.so.$(SO_VERSION) $(SAN_FLAGS)
# mcp-glib whole: the MCP client the tests and tools use lives in the
# library too, so nothing links a second copy
LIB_LIBS := $(LRG_LIBS) -Wl,--whole-archive $(MCP_GLIB_LIB) -Wl,--no-whole-archive \
	$(LRG_FEATURE_LIBS) $(DEP_LIBS) -lm

# Executables and tests link the shared librefall and export their symbols
# dynamically so C configs can call back into the host.
EXE_LDFLAGS := $(SAN_FLAGS) -Wl,--export-dynamic \
	-L$(PROJECT_ROOT)/$(OUTDIR) -llibrefall \
	-Wl,-rpath,$(PROJECT_ROOT)/$(OUTDIR) $(LRG_LIBS) $(LRG_FEATURE_LIBS) $(DEP_LIBS) -lm

# =============================================================================
# GObject Introspection
# =============================================================================

GIR_NAMESPACE := Librefall
GIR_FILE := $(GIR_NAMESPACE)-$(API_VERSION).gir
TYPELIB_FILE := $(GIR_NAMESPACE)-$(API_VERSION).typelib

# =============================================================================
# Utility targets
# =============================================================================

.PHONY: show-config
show-config:
	@echo "librefall $(VERSION) ($(BUILD_TYPE))"
	@echo "  PREFIX       = $(PREFIX)"
	@echo "  LIBDIR       = $(LIBDIR)"
	@echo "  SYSCONFDIR   = $(SYSCONFDIR)"
	@echo "  DATADIR      = $(DATADIR)"
	@echo "  OUTDIR       = $(OUTDIR)"
	@echo "  LIBREGNUM    = $(LIBREGNUM_DIR)"
	@echo "  LRG_LIBDIR   = $(LRG_LIBDIR)"
	@echo "  MCP_GLIB_DIR = $(MCP_GLIB_DIR)"
	@echo "  BUILD_GIR    = $(BUILD_GIR)"
	@echo "  ASAN/UBSAN   = $(ASAN)/$(UBSAN)"
	@echo "  scripting    = lua=$(HAS_LUAJIT) python=$(HAS_PYTHON) gjs=$(HAS_GJS) gi=$(HAS_GI) crispy=$(HAS_CRISPY)"
	@echo "  dfmod        = lz4=$(HAS_LZ4) lzma=$(HAS_LZMA) vorbisenc=$(HAS_VORBISENC)"
	@echo "  assets       = libarchive=$(HAS_LIBARCHIVE)"
