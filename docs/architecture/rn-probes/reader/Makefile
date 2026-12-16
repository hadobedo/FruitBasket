APP_TEST := check-reader
APP := t3reader
ENTRY := reader.jsx
include ../../../../sdk/react-native/app.mk

T3_SOURCE ?= $(RNPS5)/src/t3code
SYMBOLS := $(T3_SOURCE)/apps/mobile/src/components/ui/AppSymbol.android.tsx
$(B)/icons.h $(B)/icons.json &: $(RN)/icons.py $(SYMBOLS)
	mkdir -p $(B)
	python3 $< $(SYMBOLS) $(RNPS5)/mobile-deps/node_modules/@tabler/icons $(B)/icons.h
$(B)/app.js: $(B)/icons.json
RN_BUNDLE_ARGS = "$(abspath mobile/profile.cjs)" "$(abspath $(T3_SOURCE))" "$(abspath $(B)/icons.json)"
RN_FLAGS += -I. -DRN_ADAPTER='"adapter.h"' -DRN_ICONS -DT3_DIRECT
$(B)/runtime.o $(B)/rn-test: adapter.h bridge.h direct.h random.h $(B)/icons.h
$(B)/rn-test: RN_FLAGS += -DRN_TEST_DRIVER='"driver.h"'
$(B)/rn-test: driver.h
CFLAGS += -DRN_PAGING
.PHONY: check-reader
check-reader: $(B)/rn-test
	python3 -B check.py --standalone
$(B)/runtime.o $(B)/rn-test: vault.h
$(B)/vault-test: vault_test.cpp vault.h
	mkdir -p $(B)
	c++ -std=c++20 -I$(RN) $< $(call RN_TLS,host) -o $@
check-reader: check-vault
.PHONY: check-vault
check-vault: $(B)/vault-test
	$(B)/vault-test
# Extra permissions are opt-in on hardware. Desktop tests use loopback fixtures.
ifeq ($(WORKSPACE),1)
$(B)/runtime.o: RN_FLAGS += -DT3_WORKSPACE
endif
