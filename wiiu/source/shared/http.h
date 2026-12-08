// Tiny blocking HTTP/1.0 client over BSD sockets. Portable (Wii U wut + PC).
#pragma once
#include "tar.h"

typedef struct {
    int    status;          // HTTP status code, 0 if the connection failed
    Buffer body;
    char   error[128];
} HttpResult;

// server is "ip:port" (e.g. "192.168.1.20:8642"). path starts with '/'.
int http_get(const char *server, const char *path, HttpResult *res);
int http_post(const char *server, const char *path, const uint8_t *body, size_t len,
              const char *ctype, HttpResult *res);

void http_result_free(HttpResult *r);

// URL-encode s into out
void url_encode(const char *s, char *out, size_t outsz);

// Broadcast "SAVERELAY?" on UDP 8643 and wait for a hub to answer.
// On success writes "ip:port" into out and returns 0.
int hub_discover(char *out, size_t outsz, int timeout_ms);

// Optional: called about 10 times a second while waiting on the network.
extern void (*http_tick)(void);
