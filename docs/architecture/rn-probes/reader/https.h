// One fixed HTTPS origin, provisioned by the test gateway. No redirects.
#pragma once
#include "pin.h"
#include "random.h"
#include <arpa/inet.h>
#include <cstring>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace reader {
#ifdef __PROSPERO__
constexpr auto host = "192.168.1.111";
#else
constexpr auto host = "127.0.0.1";
#endif
struct Connection {
  int fd = -1;
  mbedtls_ssl_context ssl;
  mbedtls_ssl_config config;
  mbedtls_x509_crt cert;
  Connection() {
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&config);
    mbedtls_x509_crt_init(&cert);
  }
  ~Connection() {
    if (fd >= 0)
      close(fd);
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&config);
    mbedtls_x509_crt_free(&cert);
  }
  static int tx(void *ctx, const unsigned char *p, size_t n) {
    return send(*(int *)ctx, p, n, MSG_NOSIGNAL);
  }
  static int rx(void *ctx, unsigned char *p, size_t n) {
    return recv(*(int *)ctx, p, n, 0);
  }
  std::string request(const std::string &path,
                      const std::string *body = nullptr) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(43773);
    inet_pton(AF_INET, host, &addr.sin_addr);
    fd = socket(AF_INET, SOCK_STREAM, 0);
    timeval tv{10, 0};
    if (fd < 0 || setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) ||
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv) ||
        connect(fd, (sockaddr *)&addr, sizeof addr))
      return "offline";
    if (mbedtls_x509_crt_parse_der(&cert, pinned_cert, pinned_cert_len) ||
        mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_CLIENT,
                                    MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT))
      return "tls";
    mbedtls_ssl_conf_ca_chain(&config, &cert, nullptr);
    mbedtls_ssl_conf_authmode(&config, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_max_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_rng(&config, randomBytes, nullptr);
    if (mbedtls_ssl_setup(&ssl, &config) ||
        mbedtls_ssl_set_hostname(&ssl, "fruitbasket.test"))
      return "tls";
    mbedtls_ssl_set_bio(&ssl, &fd, tx, rx, nullptr);
    if (mbedtls_ssl_handshake(&ssl) || mbedtls_ssl_get_verify_result(&ssl))
      return "tls";
    auto *peer = mbedtls_ssl_get_peer_cert(&ssl);
    if (!peer || peer->raw.len != pinned_cert_len ||
        memcmp(peer->raw.p, pinned_cert, pinned_cert_len))
      return "tls";
    static const auto key = randomHex<32>();
    if (key.empty())
      return "offline";
    std::string req =
        (body ? "POST " : "GET ") + path +
        " HTTP/1.0\r\nHost: fruitbasket.test\r\nX-Reader: " + key +
        "\r\nConnection: close\r\n";
    if (body)
      req += "Content-Type: application/json\r\nContent-Length: " +
             std::to_string(body->size()) + "\r\n";
    req += "\r\n";
    if (body)
      req += *body;
    size_t sent = 0;
    while (sent < req.size()) {
      int n = mbedtls_ssl_write(&ssl, (const unsigned char *)req.data() + sent,
                                req.size() - sent);
      if (n <= 0)
        return "offline";
      sent += n;
    }
    std::string response;
    unsigned char buf[8192];
    size_t start = 0, length = 0;
    for (;;) {
      int n = mbedtls_ssl_read(&ssl, buf, sizeof buf);
      if (n <= 0)
        return "offline";
      response.append((const char *)buf, n);
      if (!start) {
        auto end = response.find("\r\n\r\n");
        if (end == std::string::npos) {
          if (response.size() > 8192)
            return "format";
          continue;
        }
        if (end < 12)
          return "format";
        auto status = response.substr(9, 3);
        if (status != "200")
          return status;
        auto pos = response.find("\r\nContent-Length: ");
        if (pos == std::string::npos || pos >= end)
          return "format";
        length = strtoul(response.c_str() + pos + 18, nullptr, 10);
        if (!length || length > 4 * 1024 * 1024)
          return "413";
        start = end + 4;
      }
      if (response.size() >= start + length)
        return response.substr(start, length);
    }
  }
};
static std::string fetch(const std::string &id, const std::string &argument,
                         bool write) {
  if (id.size() > 512 || id == "." || id == "..")
    return "invalid";
  std::string segment;
  for (unsigned char c : id) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
      segment += c;
    } else {
      constexpr char hex[] = "0123456789ABCDEF";
      segment += '%';
      segment += hex[c >> 4];
      segment += hex[c & 15];
    }
  }
  if (segment.size() > 512)
    return "invalid";
  std::string path = "/api/orchestration/threads/" + segment;
  if (write) {
    if (id.empty() || argument.empty())
      return "invalid";
    if (argument.size() > 8192)
      return "413";
    // One attempt. A disconnected response may mean the action already ran.
    return Connection().request(path + "/action", &argument);
  }
  const auto &cursor = argument;
  if (cursor.size() > 4096 ||
      cursor.find_first_not_of(
          "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") !=
          std::string::npos)
    return "invalid";
  if (id.empty())
    path = "/api/orchestration/shell?omitIdleSubagents=1&omitOlderSettled=1";
  else
    path += cursor.empty() ? "/bounded" : "/history?cursor=" + cursor;
  return Connection().request(path);
}
} // namespace reader
