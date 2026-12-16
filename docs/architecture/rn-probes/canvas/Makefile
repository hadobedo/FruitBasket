RN := ../../../../sdk/react-native
ifeq ($(READER),1)
APP := t3reader
ENTRY := ../reader/reader.jsx
export T3_READER := 1
HERMES_FLAGS := -Xes6-block-scoping
override B := build/$(if $(filter 1,$(DIRECT)),direct,reader)
endif
APP ?= rncanvas
APP_CFLAGS := -DPHONE_LIVE_PAGE=1 -DPHONE_LIVE_PAD=1 $(if $(filter 1,$(READER)),-DT3_READER)
ifeq ($(READER)$(DIRECT),11)
APP_CFLAGS += -DT3_DIRECT
endif
include ../../../../sdk/app.mk
ENGINE_JS := $(B)/canvas.js
include ../trial/engine.mk
ifeq ($(READER),1)
T3_SOURCE ?= $(RNPS5)/src/t3code
$(LAYOUT_OUTPUTS): ../../../../sdk/layout/phonekit/portrait.py
$(B)/$(APP).elf: $(RT)/portrait.h
SYMBOLS := $(T3_SOURCE)/apps/mobile/src/components/ui/AppSymbol.android.tsx
$(B)/icons.h $(B)/icons.json &: $(RN)/icons.py $(SYMBOLS)
	mkdir -p $(B)
	python3 $< $(SYMBOLS) $(RNPS5)/mobile-deps/node_modules/@tabler/icons $(B)/icons.h
$(B)/canvas.js: $(B)/icons.json
TLS := $(RNPS5)/t3tls
ENGINE_FLAGS += -DRN_ICONS -DT3_READER -I$(TLS)/session
TLS_HOST := -I$(TLS)/host/include -L$(TLS)/host/library -lmbedtls -lmbedx509 -lmbedcrypto
TLS_PS5 := -I$(TLS)/ps5/include -DMBEDTLS_NO_PLATFORM_ENTROPY -L$(TLS)/ps5/library -lmbedtls -lmbedx509 -lmbedcrypto -lSceRandom
READER_DEPS := $(B)/icons.h ../reader/random.h ../reader/bridge.h
ifeq ($(DIRECT),1)
STB := $(HERMES_SRC)/benchmarks/lib/libgui/stb
ENGINE_FLAGS += -DT3_DIRECT -DRN_THUMBNAILS -isystem $(STB)
TLS_HOST := $(filter-out -lmbedtls -lmbedx509,$(TLS_HOST))
TLS_PS5 := $(filter-out -lmbedtls -lmbedx509,$(TLS_PS5))
READER_DEPS += ../reader/direct.h $(RN)/thumbnail.h $(STB)/stb_image.h $(RN)/http.h $(RN)/random-bytes.h
else
READER_DEPS += ../reader/https.h $(TLS)/session/pin.h
endif
endif
YOGA := $(RNPS5)/src/rn/packages/react-native/ReactCommon/yoga
YOGA_SRC := $(shell find "$(YOGA)/yoga" -name '*.cpp')
ENTRY ?= demo.jsx
$(B)/assets.h $(B)/blank.png &: $(RN)/assets.py
	python3 $(RN)/assets.py $(B)
$(LAYOUT_OUTPUTS): $(B)/blank.png
$(B)/$(APP).elf $(B)/desktop-test: wire.h
.PHONY: bundle
$(B)/canvas.js: bundle ../render.cjs $(RN)/fabric-host.js $(RN)/mount.js $(RN)/styles.js $(RN)/list.js $(ENTRY)
	mkdir -p $(B)
	cd "$(RNPS5)/codegen" && node "$(abspath ../render.cjs)" canvas "$(abspath $(ENTRY))" $(if $(filter 1,$(READER)),"$(abspath ../reader/mobile/profile.cjs)" "$(abspath $(T3_SOURCE))" "$(abspath $(B)/icons.json)") > "$(abspath $@).new"
	cmp -s $@.new $@ || mv $@.new $@
	rm -f $@.new
$(B)/engine/host/app_hbc.o: | $(B)/engine/host
$(B)/engine/ps5/app_hbc.o: | $(B)/engine/ps5
$(B)/engine/host $(B)/engine/ps5:
	mkdir -p $@
$(B)/yoga-%.a: $(YOGA_SRC)
	mkdir -p $(B)/yoga-$*
	cd $(B)/yoga-$* && $(if $(filter host,$*),$(ENGINE_HOST_CXX),$(PS5_PAYLOAD_SDK)/bin/prospero-clang++) -I$(YOGA) -std=c++20 -O2 -DNDEBUG -c $(YOGA_SRC)
	ar rcs $@ $(B)/yoga-$*/*.o
DEPS := $(READER_DEPS) renderer.cpp $(RN)/tree.h $(RN)/paint.h wire.h $(B)/assets.h ../trial/stack_worker.c
$(B)/renderer: $(DEPS) $(B)/engine/host/app_hbc.o $(B)/yoga-host.a
	$(DESKTOP_CC) -D_GNU_SOURCE -c ../trial/stack_worker.c -o $(B)/worker-host.o
	$(ENGINE_HOST_CXX) $(ENGINE_FLAGS) -I$(RN) -I$(B) -I$(YOGA) -o $@ renderer.cpp $(B)/worker-host.o $(B)/engine/host/app_hbc.o $(B)/yoga-host.a $(ENGINE_LIBS_HOST) -licui18n -licuuc -licudata -pthread $(TLS_HOST)
$(B)/renderer.elf: $(DEPS) $(B)/engine/ps5/app_hbc.o $(B)/yoga-ps5.a
	$(CC) -O2 -c ../trial/stack_worker.c -o $(B)/worker.o
	$(PS5_PAYLOAD_SDK)/bin/prospero-clang++ $(ENGINE_FLAGS) -I$(RN) -I$(B) -I$(YOGA) -o $@ renderer.cpp $(B)/worker.o $(B)/engine/ps5/app_hbc.o $(B)/yoga-ps5.a $(ENGINE_LIBS_PS5) -lunwind -lc++abi -lc++ -lpthread $(TLS_PS5)

.PHONY: check-canvas
check-canvas: $(B)/renderer $(B)/desktop-test
	python3 check.py
	@set -e; $(B)/renderer & pid=$$!; trap 'kill $$pid 2>/dev/null || true' EXIT; \
	(cd $(B) && ./desktop-test); kill -0 $$pid

ifeq ($(READER),1)
.PHONY: check-reader
$(B)/keyboard-test: ../reader/keyboard_test.c app.c wire.h $(RT)/portrait.h $(LAYOUT_OUTPUTS) $(DESKTOP)/phone.c
	$(DESKTOP_CC) -std=gnu11 -O2 -Wall -I$(RT) -I$(B) -I$(DESKTOP) -I. $(APP_CFLAGS) -o $@ $(DESKTOP)/phone.c app.c $< -Wl,--wrap=phone_pad_state -pthread
check-reader: $(B)/renderer $(B)/keyboard-test
	$(B)/keyboard-test
ifneq ($(DIRECT),1)
	python3 -B ../reader/gateway_test.py
endif
	python3 -B ../reader/check.py $(if $(filter 1,$(DIRECT)),--direct,"$(TLS)/session")
endif

# Isolated upstream screen mounts. Never overwrite the paired app bundle.
ifneq ($(SCREEN),)
ifneq ($(filter home feed composer mobile,$(SCREEN)),$(SCREEN))
$(error SCREEN must be home, feed, composer or mobile)
endif
.PHONY: check-screen
$(B)/$(SCREEN).js: bundle $(B)/icons.json
	cd "$(RNPS5)/codegen" && node "$(abspath ../render.cjs)" canvas "$(abspath ../reader/$(SCREEN)/index.jsx)" "$(abspath ../reader/$(SCREEN)/profile.cjs)" "$(abspath $(T3_SOURCE))" "$(abspath $(B)/icons.json)" > "$(abspath $(B)/$(SCREEN).js)"
check-screen: $(B)/$(SCREEN).js
	cat $< ../reader/check-screen.js $(wildcard ../reader/$(SCREEN)/check.js) > $(B)/$(SCREEN).check.js
	ulimit -c 0; "$(RNPS5)/build/host/bin/hermes" -Xes6-block-scoping $(B)/$(SCREEN).check.js
.PHONY: paint-screen
paint-screen: $(B)/$(SCREEN).js $(B)/render-test
	$(HERMESC) -Xes6-block-scoping -O -emit-binary -out $(B)/$(SCREEN).hbc $<
	ulimit -c 0; $(B)/render-test $(B)/$(SCREEN).hbc $(B)/$(SCREEN).bc7
	python3 ../reader/paint-screen.py $(B)/$(SCREEN).bc7
endif

$(B)/render-test: $(RN)/render-test.cpp $(RN)/tree.h $(RN)/paint.h $(B)/icons.h $(B)/assets.h $(B)/yoga-host.a
	$(ENGINE_HOST_CXX) $(ENGINE_FLAGS) -I$(RN) -I$(B) -I$(YOGA) -o $@ $< $(B)/yoga-host.a $(ENGINE_LIBS_HOST) -licui18n -licuuc -licudata -pthread

ifeq ($(SCREEN),mobile)
# The same fixed input sequence on desktop and console, without T3 access.
MOBILE_FLAGS := -DSCREEN_SEQUENCE -I../trial -I$(RN) -I$(B) -I$(YOGA)
MOBILE_DEPS := $(RN)/render-test.cpp $(RN)/tree.h $(RN)/paint.h $(B)/assets.h $(B)/icons.h ../trial/stack_worker.c
$(B)/mobile-code.c: $(B)/mobile.js
	$(HERMESC) -Xes6-block-scoping -O -emit-binary -out $(B)/mobile-sequence.hbc $<
	xxd -i -n screen_code $(B)/mobile-sequence.hbc | sed 's/^unsigned/const unsigned/' > $@
$(B)/screen-host: $(MOBILE_DEPS) $(B)/mobile-code.c $(B)/yoga-host.a
	$(DESKTOP_CC) -D_GNU_SOURCE -c ../trial/stack_worker.c -o $(B)/test-worker.o
	$(DESKTOP_CC) -c $(B)/mobile-code.c -o $(B)/test-code.o
	$(ENGINE_HOST_CXX) $(ENGINE_FLAGS) $(MOBILE_FLAGS) -o $@ $< $(B)/test-worker.o $(B)/test-code.o $(B)/yoga-host.a $(ENGINE_LIBS_HOST) -licui18n -licuuc -licudata -pthread
$(B)/screen-test.elf: $(MOBILE_DEPS) $(B)/mobile-code.c $(B)/yoga-ps5.a
	$(CC) -O2 -c ../trial/stack_worker.c -o $(B)/test-worker-ps5.o
	$(CC) -O2 -c $(B)/mobile-code.c -o $(B)/test-code-ps5.o
	$(PS5_PAYLOAD_SDK)/bin/prospero-clang++ $(ENGINE_FLAGS) $(MOBILE_FLAGS) -o $@ $< $(B)/test-worker-ps5.o $(B)/test-code-ps5.o $(B)/yoga-ps5.a $(ENGINE_LIBS_PS5) -lunwind -lc++abi -lc++ -lpthread
.PHONY: test-sequence
test-sequence: $(B)/screen-host
	(cd $(B) && ulimit -c 0 && ./screen-host)
	for key in open right draft left; do python3 ../reader/paint-screen.py $(B)/mobile-$$key.bc7 || exit 1; done
endif
