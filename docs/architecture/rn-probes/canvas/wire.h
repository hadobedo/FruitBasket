#pragma once
#include <netinet/in.h>
#include <stdint.h>
#include <sys/socket.h>
#include <unistd.h>

enum { CHUNK = 4096 };
#ifdef T3_READER
enum { PARTS = 32, HEIGHT = 512 };
// Reuse the reserved field. Existing senders always send zero.
enum { SCROLL_LINE, SCROLL_FAST, SCROLL_PAGE };
#define FULL UINT32_MAX
#else
enum { PARTS = 16, HEIGHT = 256, FULL = 65535 };
#endif
enum { OPEN, UP, DOWN, LEFT, RIGHT, REFRESH, DRAFT, CANCEL_EDIT, EDIT_FAILED };
struct request {
  uint32_t seq;
#ifdef T3_READER
  uint32_t missing;
  uint16_t action, scroll;
  char text[768];
#else
  uint16_t missing, action;
#endif
};
struct part {
  uint32_t seq, index;
  unsigned char bytes[CHUNK];
};
static inline struct sockaddr_in canvas_address(void) {
  struct sockaddr_in addr = {0};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(0x7f000001);
#ifdef T3_DIRECT
  addr.sin_port = htons(48372);
#elif defined(T3_READER)
  addr.sin_port = htons(49180);
#else
  addr.sin_port = htons(49173);
#endif
  return addr;
}
