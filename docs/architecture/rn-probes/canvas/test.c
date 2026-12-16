#include "app_gen.h"
#include "phone_desktop.h"
#include <assert.h>
#include <unistd.h>

int main(void) {
  desktop_start();
  const struct desktop_screen *ui = desktop_screen();
  unsigned caps = PH_CAP_EXT | PH_CAP_SHOWN | PH_CAP_LIVE_PAGE;
  desktop_caps(caps);
  desktop_phone(1, 1, 1);
  desktop_event(EV_SHOW);
  desktop_advance(10);
  assert(ui->page == 1 && !ui->pictures[PIC_CANVAS].data);
  desktop_caps(caps | PH_CAP_LIVE_VISIBLE);
  for (int i = 0; i < 200 && !ui->pictures[PIC_CANVAS].data; i++) {
    desktop_advance(16);
    usleep(10000);
  }
  assert(ui->pictures[PIC_CANVAS].size == 65536);
  desktop_event(EV_BACK);
  desktop_caps(caps);
  desktop_advance(16);
  assert(ui->page == 0);
  desktop_stop();
}
