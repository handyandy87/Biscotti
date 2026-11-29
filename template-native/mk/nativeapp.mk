# Build rules for a native app on the Biscotti core (.wuhb), with no WebKit. The project's Makefile sets
# TARGET, WIIU and BISCOTTI, the engine's folder, then includes this. TITLE, the name on the Wii U Menu,
# and AUTHOR default to TARGET, and BISCOTTI_COMPONENTS, the core components the app links, to app input
# screen draw2d.
#
#   make          the app: TARGET.wuhb next to the Makefile
#   make deps     the libraries the core links, cross-built into BISCOTTI/build/deps-wiiu
#   make syntax   src through devkitPPC's compiler with -fsyntax-only, with nothing built
#
# DEPS_PREFIX is where the libraries are, BISCOTTI/build/deps-wiiu by default. make deps builds the
# ones BISCOTTI_DEPS names, the draw2d set by default, or every one with BISCOTTI_DEPS= left empty;
# the first time it runs the engine's fetch. The link runs the core's checks on the ELF and deletes
# it when the Wii U's loader would refuse it or it would break at run time: section alignment, calls
# inside the static constructor tables, stubs in front of libgcc's register save helpers, stwcx.
# without a dcbst, the native code area ceiling, any WebKit in the link and malloc's lock.
#
# A project can add targets after the include.

ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif

TITLE ?= $(TARGET)
AUTHOR ?= $(TARGET)
BISCOTTI_COMPONENTS ?= app input screen draw2d
BISCOTTI_DEPS ?= compat libxml2 libpng freetype pixman fontconfig cairo
BISCOTTI_ABS := $(abspath $(BISCOTTI))
BUILD := $(TOPDIR)/build
DEPS_PREFIX ?= $(BISCOTTI_ABS)/build/deps-wiiu
APP_FOLDER := $(shell printf '%s' '$(TARGET)' | tr 'A-Z' 'a-z')

.PHONY: all app deps syntax clean

all: app

app:
	cmake -G Ninja -S "$(WIIU)/mk/nativeapp" -B "$(BUILD)" -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake \
		-DAPP_DIR="$(TOPDIR)" -DAPP_NAME="$(TARGET)" -DAPP_TITLE="$(TITLE)" -DAPP_AUTHOR="$(AUTHOR)" \
		-DBISCOTTI_COMPONENTS="$(BISCOTTI_COMPONENTS)" -DENGINE_DIR="$(BISCOTTI_ABS)" -DDEPS_PREFIX="$(abspath $(DEPS_PREFIX))"
	ninja -C "$(BUILD)"
	cp "$(BUILD)/$(TARGET).wuhb" "$(TOPDIR)/$(TARGET).wuhb"

deps:
	@[ -d "$(BISCOTTI_ABS)/src" ] || $(MAKE) -C "$(BISCOTTI_ABS)" fetch
	sh "$(BISCOTTI_ABS)/deps/build.sh" $(BISCOTTI_DEPS)

# The core's headers need nothing from the deps.
SYNTAX_FLAGS := -std=gnu++20 -mcpu=750 -meabi -mhard-float -ffunction-sections -fdata-sections -O0 -Wall -Wextra \
	-Werror -D__WIIU__ -D__WUT__ -DAPP_NAME=\"$(TARGET)\" -DAPP_FOLDER=\"$(APP_FOLDER)\" \
	-isystem $(DEVKITPRO)/wut/include -isystem $(DEVKITPRO)/wut/usr/include -isystem $(DEVKITPRO)/portlibs/ppc/include \
	-I$(TOPDIR)/src -I$(BISCOTTI_ABS)/port/Source/WebKitLegacy/wiiu -I$(BISCOTTI_ABS)/present -I$(BISCOTTI_ABS)/media \
	-I$(BISCOTTI_ABS)/deps/compat

syntax:
	@failed=0; for file in $(wildcard $(TOPDIR)/src/*.cpp); do \
		if $(DEVKITPRO)/devkitPPC/bin/powerpc-eabi-g++ $(SYNTAX_FLAGS) -fsyntax-only "$$file"; then \
			echo "ok   $${file#$(TOPDIR)/}"; \
		else \
			echo "FAIL $${file#$(TOPDIR)/}"; failed=1; \
		fi; \
	done; exit $$failed

clean:
	rm -rf "$(TOPDIR)/build" "$(TOPDIR)/$(TARGET).wuhb"
