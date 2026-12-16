// RN_SETTLE_PROVIDER for tests/owned_settle_test.py: hands client.c the provider timing model in
// owned_settle_provider.c (nothing on the console fills fruitbasket_s0..7 yet).
#pragma once
const struct owned_provider *owned_settle_model(void);
static const struct owned_provider *rn_settle_provider(void) { return owned_settle_model(); }
