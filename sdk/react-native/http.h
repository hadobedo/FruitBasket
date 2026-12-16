#pragma once
#include <arpa/inet.h>
#include <netinet/in.h>
#include <cctype>
#include <cstdlib>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
namespace rn {
struct Socket {
  const char *server;
  int port;
  Socket(const char *server, int port) : server(server), port(port) {}
  int fd = -1;
  std::string buffer, headers;
  virtual ~Socket() {
    if (fd >= 0)
      close(fd);
  }
  virtual bool handshake() { return true; }
  virtual int writeBytes(const char *p, size_t n) {
    return send(fd, p, n, MSG_NOSIGNAL);
  }
  virtual int readBytes(char *p, size_t n) { return recv(fd, p, n, 0); }
  bool sendAll(const std::string &s) {
    size_t pos = 0;
    while (pos < s.size()) {
      auto n = writeBytes(s.data() + pos, s.size() - pos);
      if (n <= 0)
        return false;
      pos += n;
    }
    return true;
  }
  int more() {
    char buf[8192];
    int n = readBytes(buf, sizeof buf);
    if (n > 0)
      buffer.append(buf, n);
    return n;
  }
  bool take(size_t n, std::string &out) {
    while (buffer.size() < n)
      if (more() <= 0)
        return false;
    out.assign(buffer, 0, n);
    buffer.erase(0, n);
    return true;
  }
  std::string header(std::string name) {
    size_t pos = headers.find("\r\n" + name + ":");
    if (pos == std::string::npos)
      return {};
    pos = headers.find_first_not_of(" \t", pos + name.size() + 3);
    return headers.substr(pos, headers.find("\r\n", pos) - pos);
  }
  std::string start(const std::string &request) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, server, &addr.sin_addr) != 1)
      return "offline";
    timeval tv{10, 0};
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0 || setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) ||
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv) ||
        connect(fd, (sockaddr *)&addr, sizeof addr) || !handshake() ||
        !sendAll(request))
      return "offline";
    size_t end;
    while ((end = buffer.find("\r\n\r\n")) == std::string::npos)
      if (buffer.size() > 16384 || more() <= 0)
        return "offline";
    if (end < 12 || end > 16384 || buffer.compare(0, 7, "HTTP/1."))
      return "format";
    headers = buffer.substr(0, end + 2);
    buffer.erase(0, end + 4);
    bool field = false;
    for (char &c : headers) {
      if (c == '\n')
        field = true;
      else if (c == ':')
        field = false;
      else if (field)
        c = std::tolower((unsigned char)c);
    }
    return headers.substr(9, 3);
  }
  std::string readBody(size_t limit, bool *ok = nullptr) {
    if (buffer.size() > limit)
      return "413";
    auto length = header("content-length");
    if (!header("transfer-encoding").empty())
      return "format";
    if (!length.empty()) {
      if (length.find_first_not_of("0123456789") != std::string::npos)
        return "format";
      size_t n = strtoul(length.c_str(), nullptr, 10);
      if (n > limit)
        return "413";
      while (buffer.size() < n)
        if (more() <= 0)
          return "offline";
      buffer.resize(n);
    } else {
      int n;
      while ((n = more()) > 0)
        if (buffer.size() > limit)
          return "413";
      if (n < 0)
        return "offline";
    }
    if (ok)
      *ok = true;
    return std::move(buffer);
  }
};
} // namespace rn
