# Standalone engine probe and desktop tests only. Keep Hermes out of Chat View.
# make engine-test runs the desktop test. make engine-link only cross-links a C caller.
# Needs the Hermes build from ../README.md under $(RNPS5): src/hermes, build/host (hermesc, host libs), build/ps5.
ENGINE_DIR := $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))
RNPS5      ?= $(or $(TMPDIR),$(HOME)/.cache/tmp)/rnps5
HERMES_SRC ?= $(RNPS5)/src/hermes
HERMESC    ?= $(RNPS5)/build/host/bin/hermesc
ENGINE_JS  ?= $(ENGINE_DIR)/../app.js

ENGINE_INC   = -I$(HERMES_SRC)/API -I$(HERMES_SRC)/API/jsi -I$(HERMES_SRC)/public
ENGINE_FLAGS = -std=c++20 -O2 -DNDEBUG -Wall $(ENGINE_INC)
ENGINE_LIBS_PS5  = $(RNPS5)/build/ps5/jsi/libjsi.a $(RNPS5)/build/ps5/lib/libhermesvmlean_a.a
ENGINE_LIBS_HOST = $(RNPS5)/build/host/jsi/libjsi.a $(RNPS5)/build/host/lib/libhermesvmlean_a.a \
                   $(wildcard $(RNPS5)/build/host/external/boost/*/libs/context/libboost_context.a)

# the C driver (prospero-clang) leaves out the C++ runtime that prospero-clang++ adds; lld finds archive members in
# any order, and libm is in the PS5 libc. The desktop Hermes build (README) uses the system ICU and Boost.Context.
TRIAL_LIBS      = $(B)/engine.a -lunwind -lc++abi -lc++
TRIAL_HOST_LIBS = $(B)/engine-host.a -licui18n -licuuc -licudata -lstdc++ -lm

ENGINE_CHECK = @for f in $(HERMESC) $(HERMES_SRC)/API/hermes/hermes.h $(1); do test -e $$f || { \
	echo "engine.mk: missing $$f (build Hermes per docs/architecture/rn-probes/README.md, or set RNPS5)"; exit 1; }; done

# bytecode: hermesc from the same Hermes build as the VM libraries (the bytecode version must match)
$(B)/engine/app.hbc: $(ENGINE_JS)
	$(call ENGINE_CHECK,)
	@mkdir -p $(@D)
	$(HERMESC) $(HERMES_FLAGS) -O -emit-binary -out $@ $<
$(B)/engine/app_hbc.c: $(B)/engine/app.hbc
	python3 -c 'import sys; d=open(sys.argv[1],"rb").read(); print("const unsigned char trial_app_hbc[] __attribute__((aligned(16))) = {%s};\nconst unsigned int trial_app_hbc_len = %d;" % (",".join(map(str, d)), len(d)))' $< > $@

# PS5
$(B)/engine/ps5/engine.o: $(ENGINE_DIR)/engine.cpp $(ENGINE_DIR)/engine.h
	$(call ENGINE_CHECK,$(ENGINE_LIBS_PS5))
	@mkdir -p $(@D)
	$(PS5_PAYLOAD_SDK)/bin/prospero-clang++ $(ENGINE_FLAGS) -c -o $@ $<
$(B)/engine/ps5/app_hbc.o: $(B)/engine/app_hbc.c
	$(PS5_PAYLOAD_SDK)/bin/prospero-clang -O2 -c -o $@ $<
$(B)/engine.a: $(B)/engine/ps5/engine.o $(B)/engine/ps5/app_hbc.o $(ENGINE_LIBS_PS5)
	rm -f $@
	printf 'create $@\naddmod $(B)/engine/ps5/engine.o\naddmod $(B)/engine/ps5/app_hbc.o\n$(foreach l,$(ENGINE_LIBS_PS5),addlib $(l)\n)save\nend\n' | $(PS5_PAYLOAD_SDK)/bin/prospero-ar -M

# desktop
ENGINE_HOST_CXX ?= c++
$(B)/engine/host/engine.o: $(ENGINE_DIR)/engine.cpp $(ENGINE_DIR)/engine.h
	$(call ENGINE_CHECK,$(ENGINE_LIBS_HOST))
	@mkdir -p $(@D)
	$(ENGINE_HOST_CXX) $(ENGINE_FLAGS) -c -o $@ $<
$(B)/engine/host/app_hbc.o: $(B)/engine/app_hbc.c
	$(DESKTOP_CC) -O2 -c -o $@ $<
$(B)/engine-host.a: $(B)/engine/host/engine.o $(B)/engine/host/app_hbc.o $(ENGINE_LIBS_HOST)
	rm -f $@
	printf 'create $@\naddmod $(B)/engine/host/engine.o\naddmod $(B)/engine/host/app_hbc.o\n$(foreach l,$(ENGINE_LIBS_HOST),addlib $(l)\n)save\nend\n' | ar -M

$(B)/engine-test: $(ENGINE_DIR)/engine_test.c $(ENGINE_DIR)/engine.h $(B)/engine-host.a
	$(DESKTOP_CC) -std=gnu11 -O2 -Wall -Wextra -I$(ENGINE_DIR) -o $@ $< $(TRIAL_HOST_LIBS) -pthread
engine-test: $(B)/engine-test
	$(B)/engine-test

# the same driver and flags app.mk uses for $(B)/$(APP).elf
$(B)/engine-link.elf: $(ENGINE_DIR)/engine_test.c $(ENGINE_DIR)/engine.h $(B)/engine.a
	$(CC) $(CFLAGS) -I$(ENGINE_DIR) -o $@ $< $(TRIAL_LIBS) -lSceSystemService -lSceUserService -lpthread
engine-link: $(B)/engine-link.elf
	@file $<

.PHONY: engine-test engine-link
