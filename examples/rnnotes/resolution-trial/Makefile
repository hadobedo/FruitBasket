# Resolution Trial (slug rnres): opt-in, offline owned-portrait test build of ../ResolutionTrial.jsx.
# Separate from RN Notes (../Makefile, slug rnnotes), which stays as it is. Always RN_SETTLE=1 FB_OWNED_PORTRAIT=1.
#   make            -> $(OUT)/owned/rnres.elf (plain payload; no installer, nothing sent)
#   make desktop    -> $(OUT)/owned/rn-test (desktop renderer with driver.h: fallback frames + 8 owned squares, A/B)
#   make trial      -> both, then check.py (desktop A/B proof, no-network strace, ELF checks) into $(OUT)/evidence
# Output goes only to OUT (default $TMPDIR/rnres-build), never into the repo. Don't use install/send for this app.
FRUITBASKET := $(realpath $(dir $(lastword $(MAKEFILE_LIST)))../../..)
APP := rnres
ENTRY := $(abspath ../ResolutionTrial.jsx)
OUT ?= $(or $(TMPDIR),$(HOME)/.cache/tmp)/rnres-build
override OUT := $(abspath $(OUT))
override B := $(OUT)/owned
RN_SETTLE := 1
FB_OWNED_PORTRAIT := 1
export RN_SETTLE FB_OWNED_PORTRAIT
include $(FRUITBASKET)/sdk/react-native/app.mk
$(LAYOUT_OUTPUTS): $(B)/rn-mode
$(B)/rn-test: RN_FLAGS += -DRN_TEST_DRIVER='"$(abspath driver.h)"'
$(B)/rn-test: driver.h
.PHONY: desktop trial
desktop: $(B)/rn-test
trial: all desktop
	RNRES_OUT="$(OUT)" FRUITBASKET="$(FRUITBASKET)" python3 check.py
