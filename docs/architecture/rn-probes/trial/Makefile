# Opt-in only. Keep Hermes out of normal app builds and releases.
APP := chatview
PREVIEW_FLAGS ?= --int PhoneNav._widgetHeaderText=0
APP_CFLAGS := -DPHONE_LIVE_PAGE=1 -DPHONE_LIVE_PAD=1
include ../../../../sdk/app.mk
include engine.mk

$(B)/samples.h $(B)/small.png $(B)/large.png &: samples.py $(SDK_DIR)/layout/phonekit/picture.py
	mkdir -p $(B)
	python3 samples.py $(B)

$(LAYOUT_OUTPUTS): $(B)/small.png
$(B)/desktop-test $(B)/$(APP).elf: $(B)/samples.h

.PHONY: standalone
standalone: $(B)/standalone.elf
$(B)/standalone.elf: standalone.c engine.h $(B)/engine.a
	$(CC) $(CFLAGS) -o $@ standalone.c $(TRIAL_LIBS) -lpthread

.PHONY: worker-test
worker-test: $(B)/worker-test
	$(B)/worker-test
$(B)/worker-test: $(RT)/jobs.h worker_test.c app.c engine.h $(B)/engine-host.a $(B)/samples.h $(LAYOUT_OUTPUTS) $(DESKTOP)/phone.c
	$(DESKTOP_CC) -std=gnu11 -O2 -Wall -I$(RT) -I$(B) -I$(DESKTOP) $(APP_CFLAGS) -DPHONE_JOB_STACK_BYTES=2097152 -o $@ $(DESKTOP)/phone.c app.c worker_test.c $(TRIAL_HOST_LIBS) -pthread

# The desktop fake injects events directly. Also check that the chat control can take focus.
test: check-focus
.PHONY: check-focus
check-focus: $(B)/rbf/screen.rbf
	python3 -c 'from pathlib import Path; assert Path("$<").read_bytes().count(b"BehaviorSet.Behaviors.setFocus.FocusIndex") == 2, "expected entry focus on both pages"'

.PHONY: stack-test
stack-test: $(B)/stack-test
	$(B)/stack-test
$(B)/stack-test: stack_test.c engine.h $(B)/engine-host.a
	$(DESKTOP_CC) -std=gnu11 -O2 -Wall -o $@ $< $(TRIAL_HOST_LIBS) -pthread

$(B)/stack_info.elf: stack_info.c
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -o $@ $< -lpthread

$(B)/stack_worker.elf: stack_worker.c engine.h $(B)/engine.a
	$(CC) $(CFLAGS) -o $@ stack_worker.c $(TRIAL_LIBS) -lpthread
$(B)/stack_worker: stack_worker.c engine.h $(B)/engine-host.a
	$(DESKTOP_CC) -D_GNU_SOURCE -Wall -O2 -o $@ stack_worker.c $(TRIAL_HOST_LIBS) -pthread
