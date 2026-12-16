# Fixture for tests/rn_input_test.py (needs the RN toolchain: sdk/react-native/README.md). Build it in a scratch
# folder: make -C tests/rn_input_app B=$TMPDIR/rn-input-app $TMPDIR/rn-input-app/rn-test
APP := rninput
include ../../sdk/react-native/app.mk
$(B)/rn-test: RN_FLAGS += -DRN_TEST_DRIVER='"$(CURDIR)/driver.h"'
$(B)/rn-test: driver.h
