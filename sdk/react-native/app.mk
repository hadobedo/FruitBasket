APP_TEST ?= rn-test
RN := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
# Opt-in: RN_PAGE=<page index> (set before including this file) puts React Native on that page of a C app
# (phonekit.portrait.page(app, n) in layout.py). The app's own app.c keeps the entry points and hands them on (embed.h).
ifneq ($(RN_PAGE),)
APP_SRCS += $(RN)/client.c
APP_CFLAGS := -DRN_EMBED -DPHONE_LIVE_PAGE=$(RN_PAGE) -DPHONE_LIVE_PAD=1 -DPHONE_LIVE_TILES=1 -I$(RN)
else
APP_MAIN := $(RN)/client.c
APP_CFLAGS := -DPHONE_LIVE_PAGE=0 -DPHONE_LIVE_PAD=1 -DPHONE_LIVE_TILES=1 -I$(RN)
endif
# Experimental, off by default: RN_SETTLE=1 (own build folder) shows a static 512 x 1024 snapshot in the owned squares
# once the screen is quiet (settle.h). RN_SETTLE_PROVIDER=path/to/provider.h supplies the owned_provider; without one it
# builds but never takes a snapshot. Needs screen(app, owned=True).
# FB_OWNED_PORTRAIT=1 (with RN_SETTLE=1, no RN_SETTLE_PROVIDER): the snapshots go to phoned through the SDK's own
# transfer (sdk/runtime/phone_owned.h, owned_link.h). Shows only on a host with PH_CAP_OWNED; else the 384 x 640 pictures.
ifneq ($(RN_SETTLE),)
APP_CFLAGS += -DRN_SETTLE $(if $(RN_SETTLE_PROVIDER),'-DRN_SETTLE_PROVIDER="$(abspath $(RN_SETTLE_PROVIDER))"')
endif
ifneq ($(FB_OWNED_PORTRAIT),)
ifeq ($(RN_SETTLE),)
$(error FB_OWNED_PORTRAIT=1 needs RN_SETTLE=1 (and its own build folder))
endif
APP_CFLAGS += -DFB_OWNED_PORTRAIT
endif
include $(RN)/../app.mk
ENTRY ?= App.jsx
RNPS5 ?= $(or $(TMPDIR),$(HOME)/.cache/tmp)/rnps5
YOGA := $(RNPS5)/codegen/node_modules/react-native/ReactCommon/yoga
HERMES := $(RNPS5)/src/hermes
RN_FLAGS := -std=c++20 -O2 -DNDEBUG -Wall -I$(B) -I$(RN) -I$(YOGA) -I$(HERMES)/API -I$(HERMES)/API/jsi -I$(HERMES)/public -isystem $(HERMES)/benchmarks/lib/libgui/stb
# Opt-in, off by default: RN_ASPECT=1 lays the app out on 256 x 455 instead of 256 x 512, the phone screen's own 9:16,
# so nothing shows 12.5% wider than tall. The pictures (384 x 640, 512 x 1024 owned) stay the same and still fill the
# whole screen: paint.h area-filters the 910 painted rows into them. Dimensions, useWindowDimensions and Yoga all see
# 256 x 455. Any build folder; rn-mode rebuilds on a switch.
ifneq ($(RN_ASPECT),)
RN_HEIGHT := 455
RN_FLAGS += -DRN_HEIGHT=$(RN_HEIGHT)
else
RN_HEIGHT :=
endif
RN_LIBS = $(RNPS5)/build/$(1)/lib/libhermesvmlean_a.a $(RNPS5)/build/$(1)/jsi/libjsi.a
APP_LIBS += $(B)/runtime.o $(B)/yoga-ps5.a $(call RN_LIBS,ps5) -lunwind -lc++abi -lc++
CFLAGS += -DPHONE_JOB_STACK_BYTES=2097152

$(B)/assets.h: $(RN)/assets.py
	python3 $< $(B) --supersample
$(LAYOUT_OUTPUTS): $(B)/assets.h
$(B)/app.js: FORCE $(ENTRY)
	@mkdir -p $(B)
	cd "$(RNPS5)/codegen" && RN_HEIGHT=$(RN_HEIGHT) node "$(RN)/render.cjs" app "$(abspath $(ENTRY))" $(RN_BUNDLE_ARGS) > "$(abspath $@).new"
	cmp -s $@.new $@ || mv $@.new $@
	rm -f $@.new
$(B)/app.hbc: $(B)/app.js
	$(RNPS5)/build/host/bin/hermesc -Xes6-block-scoping -O -emit-binary -out $@ $<
$(B)/bytecode.h: $(B)/app.hbc
	cd $(B) && xxd -i app.hbc | sed '1s/^/alignas(16) static const /' > bytecode.h
# Yoga is built once for each compiler, in RNPS5, and copied into every build folder. (Built in a folder of its own and
# then moved, so two builds at once don't mix.)
YOGA_CXX = $(if $(filter host,$(1)),c++,$(PS5_PAYLOAD_SDK)/bin/prospero-clang++)
YOGA_KEY = $(shell { $(call YOGA_CXX,$(1)) --version; echo '$(PS5_PAYLOAD_SDK)'; } 2>&1 | cksum | cut -d' ' -f1)
YOGA_SRC := $(wildcard $(YOGA)/yoga/*/*.cpp $(YOGA)/yoga/*.cpp)
$(B)/yoga-%.a: $(YOGA_SRC)
	@mkdir -p $(B) $(RNPS5)/yoga
	@lib=$(RNPS5)/yoga/$*-$(call YOGA_KEY,$*).a; stale=; for s in $^; do [ "$$lib" -nt "$$s" ] || stale=1; done; \
	if [ -n "$$stale" ]; then echo "Yoga ($*): building $$lib"; d=$$(mktemp -d $(RNPS5)/yoga/build.XXXXXX) && \
	  (cd $$d && $(call YOGA_CXX,$*) -I$(YOGA) -std=c++20 -O2 -DNDEBUG -c $^ && ar rcs lib.a *.o) && mv $$d/lib.a $$lib; r=$$?; rm -rf $$d; [ $$r = 0 ] || exit 1; fi; \
	cp $$lib $@
RN_DEPS := $(RN)/runtime.cpp $(B)/app_gen.h $(wildcard $(RN)/*.h) $(B)/assets.h $(B)/bytecode.h
$(B)/runtime.o: $(RN_DEPS)
	$(PS5_PAYLOAD_SDK)/bin/prospero-clang++ $(RN_FLAGS) -c $< -o $@
$(B)/$(APP).elf: $(B)/runtime.o $(B)/yoga-ps5.a
$(B)/rn-test: $(RN_DEPS) $(B)/yoga-host.a
	c++ $(RN_FLAGS) -DRN_TEST $< $(B)/yoga-host.a $(call RN_LIBS,host) $(wildcard $(RNPS5)/build/host/external/boost/*/libs/context/libboost_context.a) -licui18n -licuuc -licudata -pthread $(call RN_TLS,host) -o $@
# Desktop-only preview of the whole 512 x 1024 paint buffer as eight 256 x 256
# squares: make B=$TMPDIR/<folder> RN_NATIVE=1 <test target>. It needs its own
# build folder so default frames and native frames never share a binary.
ifneq ($(RN_NATIVE),)
ifeq ($(abspath $(B)),$(abspath build))
$(error RN_NATIVE=1 needs its own build folder, e.g. B=$$TMPDIR/rn-native)
endif
$(B)/rn-test: RN_FLAGS += -DRN_NATIVE
export RN_NATIVE_TEST := $(abspath $(B)/rn-test)
endif
ifneq ($(RN_SETTLE),)
ifeq ($(abspath $(B)),$(abspath build))
$(error RN_SETTLE=1 needs its own build folder, e.g. B=$$TMPDIR/rn-settle)
endif
ifneq ($(RN_NATIVE),)
$(error RN_SETTLE and RN_NATIVE don't mix)
endif
RN_FLAGS += -DRN_SETTLE
export RN_SETTLE_TEST := $(abspath $(B)/rn-test)
$(B)/$(APP).elf: $(RN)/settle.h $(RN)/owned.h $(RN)/owned_link.h $(B)/rn-mode $(RN_SETTLE_PROVIDER)
endif
$(B)/runtime.o: $(B)/rn-mode
# Rebuild rn-test whenever the opt-in changes.
$(B)/rn-mode: FORCE
	@mkdir -p $(B)
	@echo 'native=$(RN_NATIVE) settle=$(RN_SETTLE) provider=$(RN_SETTLE_PROVIDER) owned=$(FB_OWNED_PORTRAIT) height=$(RN_HEIGHT)' > $@.new; cmp -s $@.new $@ || mv $@.new $@; rm -f $@.new
$(B)/rn-test: $(B)/rn-mode
.PHONY: rn-test
rn-test: $(B)/rn-test
	$<
	python3 $(RN)/frames.py
TLS := $(RNPS5)/t3tls
RN_TLS = -I$(TLS)/$(1)/include -L$(TLS)/$(1)/library -lmbedtls -lmbedx509 -lmbedcrypto
APP_LIBS += $(call RN_TLS,ps5) -lSceRandom
$(B)/runtime.o: RN_FLAGS += -I$(TLS)/ps5/include -DMBEDTLS_NO_PLATFORM_ENTROPY
ifneq ($(RN_CERT),)
$(B)/tls.h: $(RN_CERT) Makefile
	mkdir -p $(B)
	xxd -i -n rn_cert $< > $@
	echo '#define RN_HOST "$(RN_HOST)"' >> $@
	echo '#define RN_IP "$(RN_IP)"' >> $@
$(B)/runtime.o $(B)/rn-test: $(B)/tls.h
RN_FLAGS += -DRN_TLS
endif

$(B)/paint-test: $(RN)/paint-test.cpp $(RN)/paint.h $(B)/assets.h
	c++ -std=c++20 -O2 -I$(B) $< -o $@
.PHONY: check-paint
check-paint: $(B)/paint-test
	$<
test: check-paint
