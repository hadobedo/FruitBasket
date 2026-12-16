#pragma once
#include <cstdlib>
#include <string>
namespace rn {
#ifdef __PROSPERO__
extern "C" int sceRandomGetRandomNumber(void *, size_t);
#endif
static int randomBytes(void *, unsigned char *p, size_t size) {
#ifdef __PROSPERO__
  while (size) {
    size_t n = size > 64 ? 64 : size;
    if (sceRandomGetRandomNumber(p, n) != 0)
      return -1;
    p += n;
    size -= n;
  }
#else
  arc4random_buf(p, size);
#endif
  return 0;
}
}
