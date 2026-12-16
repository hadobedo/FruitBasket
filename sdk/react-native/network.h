#pragma once
#include "http.h"
#include <mbedtls/base64.h>
#ifdef RN_TLS
#include "random-bytes.h"
#include "tls.h"
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#endif

namespace rn {
#ifdef RN_TLS
struct Secure : Socket {
  mbedtls_ssl_context ssl;
  mbedtls_ssl_config config;
  mbedtls_x509_crt ca;
  Secure(int port) : Socket(RN_IP, port) {
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&config);
    mbedtls_x509_crt_init(&ca);
  }
  ~Secure() {
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&config);
    mbedtls_x509_crt_free(&ca);
  }
  bool handshake() override {
    if (mbedtls_x509_crt_parse_der(&ca, rn_cert, rn_cert_len) ||
        mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_CLIENT,
                                    MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT))
      return false;
    mbedtls_ssl_conf_ca_chain(&config, &ca, nullptr);
    mbedtls_ssl_conf_authmode(&config, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_rng(&config, randomBytes, nullptr);
    mbedtls_ssl_conf_max_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_2);
    if (mbedtls_ssl_setup(&ssl, &config) ||
        mbedtls_ssl_set_hostname(&ssl, RN_HOST))
      return false;
    mbedtls_ssl_set_bio(
        &ssl, &fd,
        [](void *p, const unsigned char *b, size_t n) -> int {
          return send(*(int *)p, b, n, MSG_NOSIGNAL);
        },
        [](void *p, unsigned char *b, size_t n) -> int {
          return recv(*(int *)p, b, n, 0);
        },
        nullptr);
    return !mbedtls_ssl_handshake(&ssl) && !mbedtls_ssl_get_verify_result(&ssl);
  }
  int writeBytes(const char *p, size_t n) override {
    return mbedtls_ssl_write(&ssl, (const unsigned char *)p,
                             std::min(n, size_t(16384)));
  }
  int readBytes(char *p, size_t n) override {
    int rc = mbedtls_ssl_read(&ssl, (unsigned char *)p, n);
    return rc == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY ? 0 : rc;
  }
};
#endif

struct Response {
  int status = 0;
  std::string text;
};
static Response fetch(const std::string &url, const std::string &method = "GET",
                      const std::string &headers = "",
                      const std::string &body = "") {
  bool secure = url.starts_with("https://");
  if ((!secure && !url.starts_with("http://")) || url.size() > 8192 ||
      headers.size() > 16384 || body.size() > 1048576 ||
      std::any_of(url.begin(), url.end(),
                  [](unsigned char c) { return c <= 32 || c >= 127; }) ||
      (method != "GET" && method != "POST" && method != "PUT" &&
       method != "PATCH" && method != "DELETE"))
    return {};
  auto pos = secure ? 8 : 7;
  auto end = url.find_first_of("/?#", pos);
  auto authority = url.substr(pos, end - pos);
  auto path = end == url.npos ? "/" : url.substr(end);
  path = path.substr(0, path.find('#'));
  if (!path.starts_with('/'))
    path = "/" + path;
  auto colon = authority.find(':');
  auto host = authority.substr(0, colon);
  int port = secure ? 443 : 80;
  if (colon != authority.npos) {
    auto number = authority.substr(colon + 1);
    if (number.empty() || number.size() > 5 ||
        number.find_first_not_of("0123456789") != number.npos)
      return {};
    port = atoi(number.c_str());
    if (port < 1 || port > 65535)
      return {};
  }
  std::unique_ptr<Socket> socket;
  if (!secure)
    socket = std::make_unique<Socket>(host.c_str(), port);
#ifdef RN_TLS
  else if (host == RN_HOST)
    socket = std::make_unique<Secure>(port);
#endif
  else
    return {};
  auto status =
      socket->start(method + " " + path + " HTTP/1.0\r\nHost: " + authority +
                    "\r\nConnection: close\r\n" + headers + "Content-Length: " +
                    std::to_string(body.size()) + "\r\n\r\n" + body);
  if (status.size() != 3 ||
      status.find_first_not_of("0123456789") != status.npos)
    return {};
  bool ok = false;
  auto data = socket->readBody(2 * 1024 * 1024, &ok);
  if (!ok)
    return {};
  return {atoi(status.c_str()), std::move(data)};
}
static std::string imageBytes(const std::string &url) {
  if (!url.starts_with("data:image/png;base64,") &&
      !url.starts_with("data:image/jpeg;base64,"))
    return {};
  size_t at = url.find(',') + 1, n = 0;
  if (url.size() - at > 2800000)
    return {};
  std::string bytes((url.size() - at) * 3 / 4 + 3, 0);
  if (mbedtls_base64_decode((unsigned char *)bytes.data(), bytes.size(), &n,
                            (const unsigned char *)url.data() + at,
                            url.size() - at))
    return {};
  bytes.resize(n);
  return bytes;
}
} // namespace rn
