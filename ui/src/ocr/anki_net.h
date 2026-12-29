#ifndef ANKI_NET_H
#define ANKI_NET_H
#include <stddef.h>
#include <stdint.h>
/* Sends req to host:port and reads reply into resp (NUL-terminated).
 * Returns bytes read, or -1 on connection failure. */
int anki_net_post(const char *host, uint16_t port, const char *req, size_t req_len,
                  char *resp, size_t cap, int timeout_ms);
#endif
