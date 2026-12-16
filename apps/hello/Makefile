APP := hello
# make HYBRID=1 [test|check|release]: Hello World 0.2.0, with a React Native tab (App.jsx) next to the C one. It needs
# the React Native SDK setup (sdk/react-native/README.md) and builds into build/hybrid. Without HYBRID it builds 0.1,
# C only, as before: the root build and CI need no Hermes.
ifneq ($(HYBRID),)
override B := build/hybrid
# React Native is page 1 (layout.py: portrait.page(app, 1))
RN_PAGE := 1
# 256 x 455 layout (the screen's 9:16) in the 384 x 640 pictures (layout.py: high_resolution=True)
RN_ASPECT := 1
APP_TEST := hybrid-test
export HELLO_HYBRID := 1
include ../../sdk/react-native/app.mk

# Desktop test: the real app.c, client.c, runtime.cpp (Hermes, Yoga, the painter) and App.jsx on the desktop SDK,
# with controller samples like phoned's (hybrid_test.h). Frames go to $(B)/frames, hybrid_check.py checks their pixels.
DESKTOP := $(SDK_DIR)/desktop
HT_CC = $(DESKTOP_CC) -std=gnu11 -O1 -g -Wall -I$(RT) -I$(B) -I$(DESKTOP) $(APP_CFLAGS) -DPHONE_JOB_STACK_BYTES=2097152
HT_OBJS := $(addprefix $(B)/ht-,phone.o client.o app.o)
$(B)/ht-phone.o: $(DESKTOP)/phone.c $(DESKTOP)/phone_desktop.h $(RT)/phone.h $(RT)/jobs.h $(LAYOUT_OUTPUTS)
	$(HT_CC) -Dphone_pad_state=phone_pad_state_desktop -c $< -o $@
$(B)/ht-client.o: $(RN)/client.c $(RN)/embed.h $(RN)/input.h $(RT)/phone.h $(LAYOUT_OUTPUTS)
	$(HT_CC) -c $< -o $@
$(B)/ht-app.o: app.c $(RN)/embed.h $(RT)/phone.h $(LAYOUT_OUTPUTS)
	$(HT_CC) -c $< -o $@
$(B)/hybrid-test: hybrid_test.h $(HT_OBJS) $(RN_DEPS) $(B)/yoga-host.a $(B)/rn-mode
	c++ $(RN_FLAGS) -I$(RT) -I$(DESKTOP) -DRN_TEST -DRN_TEST_DRIVER='"$(abspath hybrid_test.h)"' $(RN)/runtime.cpp $(HT_OBJS) \
		$(B)/yoga-host.a $(call RN_LIBS,host) $(wildcard $(RNPS5)/build/host/external/boost/*/libs/context/libboost_context.a) \
		-licui18n -licuuc -licudata -pthread $(call RN_TLS,host) -o $@
.PHONY: hybrid-test
hybrid-test: $(B)/hybrid-test
	rm -rf $(B)/frames && mkdir -p $(B)/frames
	$< $(B)/frames
	python3 hybrid_check.py $(B)/frames
else
include ../../sdk/app.mk
endif
