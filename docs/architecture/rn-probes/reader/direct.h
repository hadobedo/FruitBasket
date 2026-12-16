// Trusted LAN only. HTTP and WebSocket share the same fixed T3 origin.
// No redirects, proxy, cookie jar, disk credentials or automatic write retries.
#pragma once
#include "random.h"
#include "http.h"
#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cstring>
#include <mbedtls/base64.h>
#include <mbedtls/sha1.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace reader {
#ifdef __PROSPERO__
constexpr auto server = "192.168.1.111";
constexpr int port = 3773;
#else
constexpr auto server = "127.0.0.1";
constexpr int port = 43774;
#endif
static const std::string origin =
    std::string(server) + ":" + std::to_string(port);
static std::string base64(const unsigned char *bytes, size_t n) {
  unsigned char out[64];
  size_t length;
  if (mbedtls_base64_encode(out, sizeof out, &length, bytes, n))
    return {};
  return std::string((char *)out, length);
}
struct Socket : rn::Socket {
  Socket():rn::Socket(reader::server,reader::port){}
  std::string http(const std::string &path, const std::string &token,
                   const std::string &body) {
    bool pairing = path == "/oauth/token";
    bool diff = path == "/api/pull-requests/diff";
    bool post = pairing || diff || path == "/api/auth/websocket-ticket/rpc";
    if ((!post && path.rfind("/api/orchestration/", 0) != 0) ||
        path.find_first_of("\r\n ") != std::string::npos ||
        token.find_first_of("\r\n") != std::string::npos || body.size() > 2048)
      return "invalid";
    std::string req = (post ? "POST " : "GET ") + path +
                      " HTTP/1.0\r\nHost: " + origin +
                      "\r\nConnection: close\r\nAccept: "
                      "application/json\r\nx-t3-orchestration-protocol: 2\r\n";
    if (!pairing)
      req += "Authorization: Bearer " + token + "\r\n";
    if (pairing)
      req += "Content-Type: application/x-www-form-urlencoded\r\n";
    if (diff)
      req += "Content-Type: application/json\r\n";
    if (post)
      req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    auto status = start(req + "\r\n" + body);
    if (status != "200")
      return status;
    return readBody(6 * 1024 * 1024);
  }
  std::string asset(const std::string &path, bool text = false) {
    // T3 signed assets use /api/assets/<signature>/<filename>. No bearer,
    // redirects or external URLs. Reject path traversal and control bytes.
    if (path.size() > 16384 || !path.starts_with("/api/assets/") ||
        path.find_first_of("\\?#") != std::string::npos ||
        std::any_of(path.begin(), path.end(),
                    [](unsigned char c) { return c <= 32 || c >= 127; }))
      return {};
    auto slash = path.find('/', 12);
    if (slash == std::string::npos || slash == 12 || slash + 1 == path.size() ||
        path.find('/', slash + 1) != std::string::npos ||
        path.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-",
            12) != slash)
      return {};
    auto file = path.substr(slash + 1);
    if (path.substr(12, slash - 12) == "." ||
        path.substr(12, slash - 12) == ".." || file == "." || file == "..")
      return {};
    if (start(
            "GET " + path + " HTTP/1.0\r\nHost: " + origin +
            "\r\nConnection: close\r\nAccept: " + (text ? "text/*, application/json" : "image/jpeg, image/png") + "\r\n\r\n") !=
        "200")
      return {};
    bool ok = false;
    auto bytes = readBody(text ? 65536 : 2 * 1024 * 1024, &ok);
    return ok ? bytes : std::string{};
  }
  bool frame(unsigned opcode, const std::string &body) {
    unsigned char mask[4];
    if (randomBytes(nullptr, mask, 4) || body.size() > 8192)
      return false;
    std::string wire(1, char(128 | opcode));
    if (body.size() < 126)
      wire += char(128 | body.size());
    else {
      wire += char(254);
      wire += char(body.size() >> 8);
      wire += char(body.size());
    }
    wire.append((char *)mask, 4);
    for (size_t i = 0; i < body.size(); i++)
      wire += char(body[i] ^ mask[i % 4]);
    return sendAll(wire);
  }
  std::string dispatch(const std::string &ticket, const std::string &payload) {
    if (ticket.empty() || ticket.size() > 4096 ||
        ticket.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRS"
                                 "TUVWXYZ0123456789-_.~%") != std::string::npos)
      return "invalid";
    unsigned char nonce[16], digest[20];
    if (randomBytes(nullptr, nonce, sizeof nonce))
      return "offline";
    auto key = base64(nonce, sizeof nonce);
    auto challenge = key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    if (mbedtls_sha1((unsigned char *)challenge.data(), challenge.size(),
                     digest))
      return "offline";
    auto status =
        start("GET /ws?orchestrationProtocol=2&wsTicket=" + ticket +
              " HTTP/1.1\r\nHost: " + origin +
              "\r\nConnection: Upgrade\r\nUpgrade: "
              "websocket\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: " +
              key + "\r\n\r\n");
    if (status != "101")
      return status;
    if (header("sec-websocket-accept") != base64(digest, sizeof digest))
      return "format";
    if (!frame(1, payload))
      return "offline";
    std::string response, part;
    bool first = true;
    for (int i = 0; i < 32; i++) {
      if (!take(2, part))
        return "offline";
      constexpr size_t limit = 4 * 1024 * 1024;
      unsigned a = (unsigned char)part[0], op = a & 15;
      uint64_t n = (unsigned char)part[1];
      if ((a & 112) || n > 127 || (op >= 8 && (!(a & 128) || n > 125)))
        return "format";
      if (n == 126 || n == 127) {
        if (!take(n == 127 ? 8 : 2, part))
          return "offline";
        n = 0;
        for (unsigned char byte : part)
          n = (n << 8) | byte;
      }
      if (op < 8 && n > limit - response.size())
        return "413";
      if (!take(n, part))
        return "offline";
      if (op == 9) {
        if (n > 125 || !frame(10, part))
          return "offline";
        continue;
      }
      if (op == 10)
        continue;
      if (op != (first ? 1u : 0u))
        return "format";
      first = false;
      response += part;
      if (a & 128) {
        frame(8, "");
        return response;
      }
    }
    return "format";
  }
};
} // namespace reader
