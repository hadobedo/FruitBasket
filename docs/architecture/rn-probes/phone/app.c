#include "phone.h"
#include "app_gen.h"
#include "link.h"
#include <string.h>

static int fd = -1;
static unsigned sequence;
static double retry;
static int pending = 1;

void app_init(void) {
    phone_text(TXT_TITLE, "Connecting...");
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in addr = renderer_address();
    if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof addr)) {
        phone_text(TXT_TITLE, "Renderer unavailable");
        if (fd >= 0) close(fd);
        fd = -1;
    }
}

void app_tick(double now) {
    if (fd < 0 || !pending) return;
    if (now >= retry) {
        send(fd, &sequence, sizeof sequence, 0);
        retry = now + 0.4;
    }
    char msg[160];
    int n = recv(fd, msg, sizeof msg - 1, MSG_DONTWAIT);
    if (n <= (int)sizeof sequence || memcmp(msg, &sequence, sizeof sequence)) return;
    msg[n] = 0;
    char *title = msg + sizeof sequence, *count = strchr(title, '\n');
    if (!count) return;
    *count++ = 0;
    char *unit = strchr(count, '\n');
    if (!unit) return;
    *unit++ = 0;
    phone_text(TXT_TITLE, title);
    phone_text(TXT_COUNT, count);
    phone_text(TXT_UNIT, unit);
    phone_log("React commit %u: %s %s %s", sequence, title, count, unit);
    pending = 0;
}

void app_event(int ev) {
    if (ev == EV_ADD && !pending) {
        sequence++;
        pending = 1;
        retry = 0;
    }
}
void app_stop(void) { if (fd >= 0) close(fd); }
