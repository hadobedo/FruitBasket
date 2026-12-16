#pragma once
#include "random-bytes.h"
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <mbedtls/gcm.h>
#include <mbedtls/pkcs5.h>
#include <mbedtls/platform_util.h>
#include <unistd.h>

namespace vault {
#ifdef __PROSPERO__
constexpr auto path = "/data/fruitbasket/apps/t3reader/session.bin";
#else
constexpr auto path = "build/test-session.bin";
#endif
// salt | nonce | GCM tag | encrypted grant. Bind the grant to its server.
static std::string session(const std::string &op, const std::string &pass,
                           const std::string &grant,
                           const std::string &origin) {
  if (op == "exists")
    return access(path, F_OK) == 0 ? "ok" : "";
  if (op == "forget")
    return !unlink(path) || errno == ENOENT ? "ok" : "";
  if (pass.size() != 12)
    return {};
  bool save = op == "save";
  unsigned char record[44 + 8192];
  size_t n = grant.size();
  if (save) {
    if (!n || n > sizeof(record) - 44 || rn::randomBytes(nullptr, record, 28))
      return {};
  } else {
    if (op != "load")
      return {};
    FILE *f = fopen(path, "rb");
    if (!f)
      return {};
    n = fread(record, 1, sizeof record, f);
    bool valid = n > 44 && fgetc(f) == EOF && !ferror(f);
    fclose(f);
    if (!valid)
      return {};
    n -= 44;
  }
  unsigned char key[32];
  mbedtls_gcm_context ctx;
  mbedtls_gcm_init(&ctx);
  int err = mbedtls_pkcs5_pbkdf2_hmac_ext(
                MBEDTLS_MD_SHA256, (const unsigned char *)pass.data(),
                pass.size(), record, 16, 600000, sizeof key, key) ||
            mbedtls_gcm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, key, 256);
  mbedtls_platform_zeroize(key, sizeof key);
  std::string result(n, 0);
  auto aad = (const unsigned char *)origin.data();
  if (!err)
    err = save ? mbedtls_gcm_crypt_and_tag(&ctx, MBEDTLS_GCM_ENCRYPT, n,
                                           record + 16, 12, aad, origin.size(),
                                           (const unsigned char *)grant.data(),
                                           record + 44, 16, record + 28)
               : mbedtls_gcm_auth_decrypt(
                     &ctx, n, record + 16, 12, aad, origin.size(), record + 28,
                     16, record + 44, (unsigned char *)result.data());
  mbedtls_gcm_free(&ctx);
  if (err)
    return {};
  if (!save)
    return result;
  auto tmp = std::string(path) + ".new";
  unlink(tmp.c_str());
  int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
  if (fd < 0)
    return {};
  bool ok = write(fd, record, n + 44) == ssize_t(n + 44);
  if (close(fd) || !ok || rename(tmp.c_str(), path)) {
    unlink(tmp.c_str());
    return {};
  }
  return "ok";
}
} // namespace vault
