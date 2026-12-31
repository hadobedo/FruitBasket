# The phone host (phoned): the resident payload that hooks the game and hosts the apps. Build: make; send once per boot
# (before or while the game runs): make send PS5=<console ip>. Then start apps (apps/*: make send) at any time.
# Needs: python3, nasm and the PS5 payload SDK. No game files: make check (maintainers) tests against them.
SDK_DIR := .
RT      := runtime
B       := build

PS5_PAYLOAD_SDK ?= $(firstword $(wildcard $(HOME)/.local/opt/ps5-payload-sdk /opt/ps5-payload-sdk))
ifeq ($(PS5_PAYLOAD_SDK),)
$(error PS5 payload SDK not found: set PS5_PAYLOAD_SDK (https://github.com/ps5-payload-dev/sdk))
endif
LLVM_CONFIG ?= $(shell command -v llvm-config 2>/dev/null)
export LLVM_CONFIG

CC      := $(PS5_PAYLOAD_SDK)/bin/prospero-clang
CFLAGS  := -target x86_64-sie-ps5 -Wl,--build-id=sha1 -O2 -Wall -Wno-unused-function -I$(RT) -I$(B)
LAYOUT_DEPS := $(wildcard layout/phonekit/*.py)

all: $(B)/phoned.elf $(B)/audiod.elf

# audiod: app audio's mixer, a resident payload started at boot; it starts the speaker service (audiod/service.c, its
# own ELF run inside SceShellUI, linked in by blob.S) while no game runs
$(B)/spk_service.elf: audiod/service.c audiod/mix.h audiod/spk_proto.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -o $@ audiod/service.c -lSceAudioOut -lSceUserService

$(B)/audiod.elf: audiod/audiod.c audiod/audio_out.c audiod/inject.c audiod/inject_stub.S audiod/blob.S audiod/inject.h $(RT)/copy_bounds.h audiod/shellui_turn.h audiod/spk_proto.h audiod/audio_out.h $(RT)/audio_proto.h $(RT)/phone.h $(RT)/proto.h $(B)/spk_service.elf
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -DSPK_ELF='"$(B)/spk_service.elf"' -o $@ $(filter %.c %.S,$^) -lkernel_sys

# its version: FB_VERSION (proto.h) - build/phoned.version, the repo's "phoned" package; a newer installed one takes over
# from an older running one. A test build keeps the version: one of the same version takes over by its build stamp
# (FB_STAMP, the newest input's time), so the version shown is never a timestamp
FB_VER := $(shell sed -n 's/^\#define FB_VERSION *"\([^"]*\)".*/\1/p' $(RT)/proto.h $(RT)/audio_proto.h)
PHONED_SRC := $(RT)/host.c $(RT)/fbnotify.h $(RT)/fblog.h $(RT)/audio_settings.h $(RT)/audio_proto.h $(RT)/audio_host.h $(RT)/owntex.c $(RT)/edit.c $(RT)/proto.h $(RT)/fbutil.h $(RT)/sha256.h $(RT)/copy_bounds.h $(RT)/foreground_pad.h $(RT)/home_pages.h $(RT)/capacity.h $(RT)/look_again.h $(RT)/fbgame.h $(RT)/power_state.h
PHONED_GEN := $(B)/files.h $(B)/caves.h $(B)/store.h $(B)/gamesyms.h
# (the same stamp in phoned and its slim copy: neither takes over from the other)
PHONED_STAMP = '"PHSTAMP:$(shell cat $(PHONED_SRC) $(PHONED_GEN) | sha1sum | cut -c1-16):$(shell stat -c %Y $(PHONED_SRC) $(PHONED_GEN) | sort -n | tail -1)"'
$(B)/phoned.elf: $(PHONED_SRC) $(PHONED_GEN) $(B)/rest.h
	$(eval PV := $(FB_VER))
	$(CC) $(CFLAGS) -DPHONED_VERSION='"$(PV)"' -DFB_STAMP=$(PHONED_STAMP) -o $@ $(RT)/host.c -lkernel_sys -lpthread
	echo $(PV) > $(B)/phoned.version

# Rest Mode (host.c rest_leave): phoned leaves before the PS5 sleeps; waker.elf brings back wake.elf, the same phoned
# without the packages it installs. phoned carries both and writes them to the drive.
$(B)/wake.elf: $(PHONED_SRC) $(PHONED_GEN)
	$(CC) $(CFLAGS) -DFB_WAKE_COPY -DPHONED_VERSION='"$(FB_VER)"' -DFB_STAMP=$(PHONED_STAMP) -o $@ $(RT)/host.c -lkernel_sys -lpthread
$(B)/waker.elf: $(RT)/waker.c $(RT)/power_state.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -o $@ $(RT)/waker.c -lkernel_sys
$(B)/rest.h: $(B)/wake.elf $(B)/waker.elf tools/embed.py
	python3 tools/embed.py $@ WAKE_ELF=$(B)/wake.elf WAKER_ELF=$(B)/waker.elf
	@touch $@

# experimental, opt-in: phoned with owned portrait snapshots (host.c FB_OWNED_PORTRAIT, sdk/runtime/owned_surface.h),
# built on its own (build/phoned-owned.elf; phoned.elf never has it). OWNED_PORTRAIT_PROVIDER=path/provider.h: the
# header defining fb_owned_provider() (host.c says what it needs); without one there is no provider, so no app is told
# it can send. owned_gallery.h is listed for runtime/owned_gallery_provider.h, which includes it.
# Send it like phoned.elf: make send-owned PS5=<console ip>
OWNED_PORTRAIT_PROVIDER ?=
OWNED_DEFS := -DFB_OWNED_PORTRAIT $(if $(OWNED_PORTRAIT_PROVIDER),'-DFB_OWNED_PORTRAIT_PROVIDER="$(abspath $(OWNED_PORTRAIT_PROVIDER))"')
$(B)/phoned-owned.elf: $(B)/rest.h $(PHONED_SRC) $(RT)/owned_surface.h $(RT)/owned_surface_host.h $(RT)/owned_gallery.h $(B)/owned-mode $(PHONED_GEN) $(OWNED_PORTRAIT_PROVIDER)
	$(eval PV := $(FB_VER))
	$(CC) $(CFLAGS) $(OWNED_DEFS) -DPHONED_VERSION='"$(PV)"' -DFB_STAMP='"PHSTAMP:$(shell cat $^ | sha1sum | cut -c1-16):$(shell stat -c %Y $^ | sort -n | tail -1)"' -o $@ $(RT)/host.c -lkernel_sys -lpthread
$(B)/owned-mode: FORCE
	@mkdir -p $(B)
	@echo '$(OWNED_DEFS)' | cmp -s - $@ || echo '$(OWNED_DEFS)' > $@
owned: $(B)/phoned-owned.elf
send-owned: $(B)/phoned-owned.elf
	@test -n "$(PS5)" || { echo "set PS5=<console ip>"; exit 1; }
	python3 tools/send.py $(PS5) $<
FORCE:

# the game address tables (game/<version>.txt), checked by phoned for apps (phone_sym): docs/internals.md
$(B)/gamesyms.h: $(wildcard game/*.txt) tools/gametable.py
	@mkdir -p $(B)
	python3 tools/gametable.py check $(wildcard game/*.txt)
	python3 tools/gametable.py header $@ $(wildcard game/*.txt)

$(B)/files.h: $(LAYOUT_DEPS)
	python3 -c 'import sys; sys.path.insert(0, "layout"); from phonekit import framework; framework.build(sys.argv[1])' $(B)

# the FruitBasket app, built into phoned (phoned installs / repairs it)
STORE := ../apps/fruitbasket
$(B)/store.h: store-app $(B)/audiod.elf audiod/app.json
	@mkdir -p $(B)
	python3 tools/embed.py $@.new STORE_ELF=$(STORE)/build/fruitbasket.elf STORE_JSON=$(STORE)/build/app.json AUDIOD_ELF=$(B)/audiod.elf AUDIOD_JSON=audiod/app.json
	@cmp -s $@.new $@ && rm $@.new || mv $@.new $@
store-app:
	$(MAKE) -C $(STORE)

# maintainers: run the edit programs on the game's own files and check the needles (needs GTA6_UI_DIR)
check:
	@test -n "$(GTA6_UI_DIR)" || { echo "set GTA6_UI_DIR to the extracted UI files"; exit 1; }
	python3 -c 'import sys; sys.path.insert(0, "layout"); from phonekit import framework; framework.check(sys.argv[1])' $(B)

$(B)/caves.h: $(wildcard $(RT)/*.asm) $(RT)/spring.inc $(RT)/host.c $(RT)/mkcaves.py
	python3 $(RT)/mkcaves.py $(B)

PS5 ?=
send: $(B)/phoned.elf
	@test -n "$(PS5)" || { echo "set PS5=<console ip>"; exit 1; }
	python3 tools/send.py $(PS5) $<

clean:
	rm -rf $(B)

.PHONY: all send clean check store-app owned send-owned FORCE
