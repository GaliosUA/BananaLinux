/* anki_net.c: tiny POSIX HTTP client for AnkiConnect (blocking). */
#include "anki_net.h"
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>

static int set_timeout(int fd, int timeout_ms) {
    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return 0;
}

int anki_net_post(const char *host, uint16_t port, const char *req, size_t req_len,
                  char *resp, size_t cap, int timeout_ms) {
    if (!host || !host[0] || !req || !resp || cap == 0) return -1;
    resp[0] = '\0';
    char portstr[16];
    snprintf(portstr, sizeof(portstr), "%u", (unsigned)port);
    struct addrinfo hints; memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *res = NULL;
    if (getaddrinfo(host, portstr, &hints, &res) != 0 || !res) return -1;
    int fd = -1;
    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        set_timeout(fd, timeout_ms > 0 ? timeout_ms : 4000);
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) return -1;

    size_t sent = 0;
    while (sent < req_len) {
        ssize_t n = send(fd, req + sent, req_len - sent, 0);
        if (n <= 0) { close(fd); return -1; }
        sent += (size_t)n;
    }
    /* half-close write so server sees EOF for bodyless/content-length requests */
    shutdown(fd, SHUT_WR);

    size_t got = 0;
    while (got + 1 < cap) {
        ssize_t n = recv(fd, resp + got, cap - 1 - got, 0);
        if (n == 0) break;
        if (n < 0) { if (errno == EINTR) continue; break; }
        got += (size_t)n;
    }
    resp[got] = '\0';
    close(fd);
    return (int)got;
}
