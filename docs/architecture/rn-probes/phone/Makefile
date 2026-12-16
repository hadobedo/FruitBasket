APP := rndemo
include ../../../../sdk/app.mk
ENGINE_JS := $(B)/counter.js
include ../trial/engine.mk
$(B)/$(APP).elf $(B)/desktop-test: link.h

$(B)/counter.js: ../render.cjs ../../../../sdk/react-native/fabric-host.js counter.js
	mkdir -p $(B)
	cd "$(RNPS5)/codegen" && node "$(abspath ../render.cjs)" phone > "$(abspath $@).new"
	mv $@.new $@

$(B)/renderer.elf: renderer.cpp link.h ../trial/stack_worker.c $(B)/engine/ps5/app_hbc.o
	$(CC) -O2 -c ../trial/stack_worker.c -o $(B)/worker.o
	$(PS5_PAYLOAD_SDK)/bin/prospero-clang++ $(ENGINE_FLAGS) -o $@ renderer.cpp $(B)/worker.o $(B)/engine/ps5/app_hbc.o $(ENGINE_LIBS_PS5) -lunwind -lc++abi -lc++ -lpthread

$(B)/renderer: renderer.cpp link.h ../trial/stack_worker.c $(B)/engine/host/app_hbc.o
	$(DESKTOP_CC) -D_GNU_SOURCE -c ../trial/stack_worker.c -o $(B)/worker-host.o
	$(ENGINE_HOST_CXX) $(ENGINE_FLAGS) -o $@ renderer.cpp $(B)/worker-host.o $(B)/engine/host/app_hbc.o $(ENGINE_LIBS_HOST) -licui18n -licuuc -licudata -pthread

$(B)/engine/host/app_hbc.o: | $(B)/engine/host
$(B)/engine/ps5/app_hbc.o: | $(B)/engine/ps5
$(B)/engine/host $(B)/engine/ps5:
	mkdir -p $@

.PHONY: check-renderer
check-renderer: $(B)/renderer $(B)/desktop-test
	@set -e; $(B)/renderer & pid=$$!; trap 'kill $$pid 2>/dev/null || true' EXIT; \
	(cd $(B) && ./desktop-test); kill -0 $$pid
