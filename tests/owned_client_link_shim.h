// owned_client_link_shim.h - forced into sdk/runtime/client.c (-include) by tests/owned_client_link_test.py so the
// real client.c runs on the PC: its /data paths go under the test's own folder, its main() becomes client_main() (a
// thread of the test), and every sendto passes through the test (which checks MSG_DONTWAIT and can say EAGAIN).
#pragma once
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>

FILE *olt_fopen(const char *path, const char *mode);
int olt_mkdir(const char *path, mode_t mode);
int olt_stat(const char *path, struct stat *st);
int olt_unlink(const char *path);
int olt_rename(const char *from, const char *to);
ssize_t olt_sendto(int fd, const void *buf, size_t n, int flags, const struct sockaddr *to, socklen_t len);

#define fopen(p, m) olt_fopen(p, m)
#define mkdir(p, m) olt_mkdir(p, m)
#define stat(p, s) olt_stat(p, s)
#define unlink(p) olt_unlink(p)
#define rename(a, b) olt_rename(a, b)
#define sendto(a, b, c, d, e, f) olt_sendto(a, b, c, d, e, f)
#define main client_main
