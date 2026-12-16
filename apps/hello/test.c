// Exercise the generated names and the same job delivery path as the console client.
#include <assert.h>
#include <pthread.h>
#include <string.h>
#include "phone_desktop.h"
#include "app_gen.h"

static pthread_t loop;
static int stopped;

static void *work(void *arg) {
    assert(!pthread_equal(loop, pthread_self()));
    return arg;
}

static void done(void *result, int status, void *arg) {
    assert(pthread_equal(loop, pthread_self()));
    assert(status == PHONE_JOB_DONE && result == arg);
    phone_text(TXT_TAPS, result);
}

void app_stop(void) { stopped++; }

int main(void) {
    loop = pthread_self();
    desktop_start();
    const struct desktop_screen *ui = desktop_screen();
    assert(!strcmp(ui->texts[TXT_TAPS], "0 of 10"));
    for (int i = 0; i < 10; i++) desktop_event(EV_HELLO_TAP);
    assert(ui->ints[INT_GOAL] && ui->ints[INT_TAPS] == ui->ints[INT_TARGET]);
    desktop_event(EV_HELLO_RESET);
    assert(!ui->ints[INT_GOAL] && !ui->ints[INT_TAPS]);

    assert(phone_job(work, "ready", done) > 0);
    assert(!desktop_wait_jobs(2000));
    desktop_advance(1);
    assert(!strcmp(ui->texts[TXT_TAPS], "ready"));
    desktop_stop();
    assert(stopped == 1);
    return 0;
}
