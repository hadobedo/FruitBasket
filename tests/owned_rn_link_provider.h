// RN_SETTLE_PROVIDER for tests/owned_rn_link_test.py: sdk/react-native/client.c's settle path through the real
// owned_link.h, with phone_owned.h's calls answered by tests/owned_rn_link_test.c (the real owned_surface_client.h and
// owned_surface_host.h in one process, a byte-checking host provider behind them).
#pragma once
#include "owned_link.h"
const struct owned_link_ops *orl_ops(void);
static struct owned_link rn_link;
#define RN_SETTLE_LINK (&rn_link)
static const struct owned_provider *rn_settle_provider(void) { return owned_link_init(&rn_link, orl_ops()); }
