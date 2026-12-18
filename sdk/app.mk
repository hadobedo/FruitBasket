# Shared build for a phone app. An app's Makefile sets APP (output name) and includes this file:
#   APP := hello
#   include ../../sdk/app.mk
# Inputs: layout.py (screen, events, name, icon), app.c (+ APP_SRCS). Output: build/$(APP).elf (needs the host, phoned,
# running on the console: sdk/Makefile); make release: build/install-$(APP).elf, which installs the app into
# /data/fruitbasket/apps/<slug>/ and starts it. Needs: python3 (numpy, Pillow) and the PS5 payload SDK.
SDK_DIR := $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))
RT      := $(SDK_DIR)/runtime
B       := build

# PS5 payload SDK: $(PS5_PAYLOAD_SDK), else the first of these that exists
ifneq ($(filter-out layout preview test rn-test check clean,$(or $(MAKECMDGOALS),all)),)
PS5_PAYLOAD_SDK ?= $(firstword $(wildcard $(HOME)/.local/opt/ps5-payload-sdk /opt/ps5-payload-sdk))
ifeq ($(PS5_PAYLOAD_SDK),)
$(error PS5 payload SDK not found: set PS5_PAYLOAD_SDK (https://github.com/ps5-payload-dev/sdk))
endif
endif
# the SDK runs the host's clang/lld through llvm-config; prefer the unversioned (main) LLVM, which has its lld
LLVM_CONFIG ?= $(shell command -v llvm-config 2>/dev/null)
export LLVM_CONFIG

CC      := $(PS5_PAYLOAD_SDK)/bin/prospero-clang
APP_CFLAGS ?=
CFLAGS  := -target x86_64-sie-ps5 -Wl,--build-id=sha1 -O2 -Wall -Wno-unused-function -I$(RT) -I$(B) $(APP_CFLAGS)
APP_MAIN ?= app.c
APP_SRCS ?=
APP_LIBS ?=
APP_DEPS ?=
LAYOUT_DEPS := $(wildcard $(SDK_DIR)/layout/phonekit/*.py)
include $(SDK_DIR)/kwrap.mk   # every kernel_* call in the app behind one lock (kwrap.c: the primitive isn't thread-safe)

all: $(B)/$(APP).elf

$(B)/$(APP).elf: $(APP_MAIN) $(APP_SRCS) $(APP_DEPS) $(RT)/client.c $(RT)/emoji_text.h $(RT)/emoji_bmp.h $(RT)/text_input.h $(RT)/fbcode.h $(RT)/fbnotify.h $(RT)/fblog.h $(RT)/phone.h $(RT)/jobs.h $(RT)/phone_status.h $(RT)/proto.h $(RT)/audio_proto.h $(RT)/pad_input.h $(RT)/fbgame.h $(RT)/phone_owned.h $(RT)/owned_surface.h $(RT)/owned_surface_client.h $(FB_KWRAP_SRC) $(B)/screen.h $(B)/app_gen.h $(B)/pictures.h
	$(CC) $(CFLAGS) -o $@ $(RT)/client.c $(FB_KWRAP_SRC) $(APP_MAIN) $(APP_SRCS) $(APP_LIBS) $(FB_KWRAP_LDFLAGS) -lSceSystemService -lSceUserService -lpthread

LAYOUT_OUTPUTS := $(addprefix $(B)/,screen.h app_gen.h pictures.h app.json rbf/screen.rbf)
$(LAYOUT_OUTPUTS) &: layout.py $(LAYOUT_DEPS) $(RT)/proto.h
	python3 layout.py $(B)

layout: $(LAYOUT_OUTPUTS)

preview: layout
	python3 $(SDK_DIR)/tools/render.py . --rbf $(B)/rbf/screen.rbf --out $(B)/preview/app.html $(PREVIEW_FLAGS)

# before a release: slug, version, icon and app.json (sdk/tools/check_app.py; builds the layout, no PS5 SDK needed).
# REPO=<repo dir>: also compare the version with that FruitBasket repo's
REPO ?=
check:
	@python3 $(SDK_DIR)/tools/check_app.py --make "$(MAKE)" --build "$(B)" $(if $(REPO),--repo $(REPO)) .

DESKTOP_CC ?= cc
DESKTOP := $(SDK_DIR)/desktop
ifdef APP_TEST
test: $(APP_TEST)
else
test: $(if $(wildcard test.c),$(B)/desktop-test)
ifeq ($(wildcard test.c),)
	@echo "$(APP): add test.c with a desktop test main()"; exit 1
else
	cd $(B) && ./desktop-test
endif

endif
$(B)/desktop-test: test.c app.c $(APP_SRCS) $(DESKTOP)/phone.c $(DESKTOP)/phone_desktop.h $(RT)/phone.h $(RT)/jobs.h $(RT)/phone_status.h $(RT)/fbgame.h $(LAYOUT_OUTPUTS)
	$(DESKTOP_CC) -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter -I$(RT) -I$(B) -I$(DESKTOP) $(APP_CFLAGS) -o $@ $(DESKTOP)/phone.c app.c $(APP_SRCS) test.c $(APP_LIBS) -pthread

# installer: the app's payload + app.json + optional icon, also readable by repo.py. INCLUDE_ELF + INCLUDE_JSON: a
# payload the app needs (its ELF and its app.json, "kind": "payload"), carried in the same installer and installed with it
INCLUDE_ELF ?=
INCLUDE_JSON ?=
release: $(B)/install-$(APP).elf
$(B)/install_gen.h: $(B)/$(APP).elf $(B)/app.json $(INCLUDE_ELF) $(INCLUDE_JSON) $(SDK_DIR)/tools/embed.py $(SDK_DIR)/tools/repo.py FORCE
	python3 $(SDK_DIR)/tools/embed.py --installer $@ APP_ELF=$(B)/$(APP).elf APP_JSON=$(B)/app.json $(if $(wildcard $(B)/icon.bc7),APP_ICON=$(B)/icon.bc7) $(if $(INCLUDE_ELF),INC_ELF=$(INCLUDE_ELF) INC_JSON=$(INCLUDE_JSON))
$(B)/inc_gen.h: $(INCLUDE_JSON) $(SDK_DIR)/tools/payload.py FORCE
	python3 $(SDK_DIR)/tools/payload.py --prefix INC $@ $(INCLUDE_JSON)
$(B)/install-$(APP).elf: $(RT)/install.c $(RT)/fbnotify.h $(RT)/proto.h $(B)/app_gen.h $(B)/install_gen.h $(B)/inc_gen.h
	$(CC) $(CFLAGS) -o $@ $(RT)/install.c -lkernel_sys

# send to the console's ELF loader: make send PS5=192.168.1.x
PS5 ?=
send: $(B)/$(APP).elf
	@test -n "$(PS5)" || { echo "set PS5=<console ip>"; exit 1; }
	python3 $(SDK_DIR)/tools/send.py $(PS5) $<

clean:
	rm -rf $(B)

FORCE:
.PHONY: all release send clean layout preview test check FORCE
