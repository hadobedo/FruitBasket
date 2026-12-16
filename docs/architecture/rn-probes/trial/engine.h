// Hermes smoke test for the PS5 trial app. One call makes a Hermes VM, runs the bytecode of ../app.js that is built
// into build/engine.a, checks its result and its promise callback, collects garbage once, then frees the VM.
// Blocking (milliseconds on a desktop): call it from a job worker, never from the main loop. Calls must not overlap.
#ifndef TRIAL_ENGINE_H
#define TRIAL_ENGINE_H
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TRIAL_SUMMARY_MAX 240   // longest summary, not counting the NUL

enum {
    TRIAL_OK = 0,
    TRIAL_E_ARGS = 1,        // summary NULL or capacity 0 (nothing written)
    TRIAL_E_BUSY = 2,        // another trial_run is still going
    TRIAL_E_VM = 3,          // the VM could not be made
    TRIAL_E_JS = 4,          // the script threw
    TRIAL_E_RESULT = 5,      // the script's value was not the expected JSON
    TRIAL_E_PROMISE = 6,     // the promise callback ran too early or never ran
    TRIAL_E_INTERNAL = 7,    // any other C++ exception
};

// Writes one line (at most min(capacity - 1, TRIAL_SUMMARY_MAX) characters, always NUL-terminated) and returns
// TRIAL_OK, or a TRIAL_E_* code with the reason in the summary. On success, for example:
//   "hermes ok vm=2.1ms run=0.9ms gc=0.4ms free=0.3ms heap=404K/8192K gc_left=284K gcs=3 hbc=1252B"
// vm = making the VM (cold start), run = evaluating the bytecode and draining microtasks, gc = one explicit full
// collection, free = tearing the VM down; heap = bytes in use / heap size before the explicit GC, gc_left = in use
// after it, gcs = collections so far (young and full, the explicit one included). Numbers come from Hermes's own heap counters, not the
// process (resident size is not reported: the PS5 build stubs it to 0).
int trial_run(char *summary, size_t capacity);

#ifdef __cplusplus
}
#endif
#endif
