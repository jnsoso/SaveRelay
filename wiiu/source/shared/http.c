#include "http.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <sys/select.h>
#include <fcntl.h>
#include <errno.h>

#define CONNECT_TIMEOUT_S 4
#define IO_TIMEOUT_S      20

// Called now and then while waiting on the network, so the app can keep its
// loading animation moving. The plugin leaves it unset.
void (*http_tick)(void) = 0;

// Wait until the socket can be read (or written). Returns >0 when ready, 0 on timeout.
// Waits in short slices and calls http_tick every time - also while data is flowing - so
// the loading animation keeps moving smoothly (http_tick decides how often to draw).
static int wait_ready(int s, int for_write, int seconds) {
    // Short slices (2 ms): a frame takes ~17 ms to draw and show, so with 16 ms slices the next
    // frame could only start ~33 ms after the last one - the animation ran at 30 fps.
    for (int slice = 0; slice < seconds * 500; slice++) {
        fd_set set;
        FD_ZERO(&set);
        FD_SET(s, &set);
        struct timeval tv = { 0, 2000 };
        int r = select(s + 1, for_write ? NULL : &set, for_write ? &set : NULL, NULL, &tv);
        if (http_tick) http_tick();
        if (r != 0) return r;
    }
    return 0;
}

static int connect_server(const char *server, HttpResult *res) {
    char host[64];
    int port = 8642;
    snprintf(host, sizeof(host), "%s", server);
    char *colon = strchr(host, ':');
    if (colon) { *colon = 0; port = atoi(colon + 1); }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    if (inet_aton(host, &addr.sin_addr) == 0) {
        snprintf(res->error, sizeof(res->error), "bad hub address '%s' (use an IP)", host);
        return -1;
    }
    int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s < 0) { snprintf(res->error, sizeof(res->error), "socket() failed"); return -1; }

    // Connect without blocking, so a hub that's off or firewalled can't freeze the app.
    int flags = fcntl(s, F_GETFL, 0);
    fcntl(s, F_SETFL, flags | O_NONBLOCK);
    int rc = connect(s, (struct sockaddr *)&addr, sizeof(addr));
    if (rc != 0 && (errno == EINPROGRESS || errno == EWOULDBLOCK || errno == EALREADY)) {
        rc = -1;
        if (wait_ready(s, 1, CONNECT_TIMEOUT_S) > 0) {
            int err = 0;
            socklen_t el = sizeof(err);
            if (getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0) rc = 0;
        }
    }
    if (rc != 0) {
        snprintf(res->error, sizeof(res->error), "can't reach hub at %s", server);
        close(s);
        return -1;
    }
    fcntl(s, F_SETFL, flags & ~O_NONBLOCK);
    return s;
}

static int send_all(int s, const uint8_t *p, size_t n) {
    while (n) {
        size_t chunk = n > 32768 ? 32768 : n;
        if (wait_ready(s, 1, IO_TIMEOUT_S) <= 0) return -1;
        ssize_t w = send(s, p, chunk, 0);
        if (w <= 0) return -1;
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static int request(const char *server, const char *method, const char *path,
                   const uint8_t *body, size_t blen, const char *ctype, HttpResult *res) {
    memset(res, 0, sizeof(*res));
    int s = connect_server(server, res);
    if (s < 0) return -1;

    char hdr[1024];
    int hl;
    if (body)
        hl = snprintf(hdr, sizeof(hdr),
                      "%s %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: SaveRelay-WiiU/1\r\n"
                      "Content-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
                      method, path, server, ctype ? ctype : "application/octet-stream", blen);
    else
        hl = snprintf(hdr, sizeof(hdr),
                      "%s %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: SaveRelay-WiiU/1\r\n"
                      "Connection: close\r\n\r\n", method, path, server);

    if (send_all(s, (const uint8_t *)hdr, (size_t)hl) || (body && send_all(s, body, blen))) {
        snprintf(res->error, sizeof(res->error), "send failed");
        close(s);
        return -1;
    }

    Buffer raw = {0};
    uint8_t tmp[16384];
    for (;;) {
        ssize_t r = wait_ready(s, 0, IO_TIMEOUT_S) > 0 ? recv(s, tmp, sizeof(tmp), 0) : -1;
        if (r < 0) {
            snprintf(res->error, sizeof(res->error), "receive failed / timed out");
            close(s);
            buf_free(&raw);
            return -1;
        }
        if (r == 0) break;
        if (raw.len + (size_t)r > raw.cap) {
            size_t nc = raw.cap ? raw.cap * 2 : 65536;
            while (nc < raw.len + (size_t)r) nc *= 2;
            uint8_t *n = realloc(raw.data, nc);
            if (!n) { snprintf(res->error, sizeof(res->error), "out of memory"); close(s); buf_free(&raw); return -1; }
            raw.data = n;
            raw.cap = nc;
        }
        memcpy(raw.data + raw.len, tmp, (size_t)r);
        raw.len += (size_t)r;
    }
    close(s);

    // find end of headers
    size_t hend = 0;
    for (size_t i = 0; i + 3 < raw.len; i++) {
        if (!memcmp(raw.data + i, "\r\n\r\n", 4)) { hend = i + 4; break; }
    }
    if (!hend || raw.len < 12 || memcmp(raw.data, "HTTP/", 5)) {
        snprintf(res->error, sizeof(res->error), "bad reply from hub");
        buf_free(&raw);
        return -1;
    }
    const char *sp = memchr(raw.data, ' ', hend);
    res->status = sp ? atoi(sp + 1) : 0;

    size_t blen2 = raw.len - hend;
    res->body.data = malloc(blen2 + 1);
    if (!res->body.data) { snprintf(res->error, sizeof(res->error), "out of memory"); buf_free(&raw); return -1; }
    memcpy(res->body.data, raw.data + hend, blen2);
    res->body.data[blen2] = 0;     // handy for text replies
    res->body.len = blen2;
    res->body.cap = blen2 + 1;
    buf_free(&raw);

    if (res->status != 200) {
        // hub sends "ERR message" bodies
        snprintf(res->error, sizeof(res->error), "hub said: %.100s", (char *)res->body.data);
        char *nl = strchr(res->error, '\n');
        if (nl) *nl = 0;
        return -1;
    }
    return 0;
}

int http_get(const char *server, const char *path, HttpResult *res) {
    return request(server, "GET", path, NULL, 0, NULL, res);
}

int http_post(const char *server, const char *path, const uint8_t *body, size_t len,
              const char *ctype, HttpResult *res) {
    return request(server, "POST", path, body, len, ctype, res);
}

void http_result_free(HttpResult *r) { buf_free(&r->body); }

void url_encode(const char *s, char *out, size_t outsz) {
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (; *s && o + 4 < outsz; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out[o++] = (char)c;
        } else {
            out[o++] = '%';
            out[o++] = hex[c >> 4];
            out[o++] = hex[c & 15];
        }
    }
    out[o] = 0;
}

int hub_discover(char *out, size_t outsz, int timeout_ms) {
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) return -1;
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));

    struct sockaddr_in to;
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_port = htons(8643);
    to.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    const char *msg = "SAVERELAY?";
    for (int attempt = 0; attempt < 3; attempt++) {
        sendto(s, msg, strlen(msg), 0, (struct sockaddr *)&to, sizeof(to));
        char buf[64];
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        // wait for an answer with select() (works everywhere, including the Wii U)
        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(s, &rd);
        struct timeval wait = { timeout_ms / 1000, (timeout_ms % 1000) * 1000 };
        if (select(s + 1, &rd, NULL, NULL, &wait) <= 0) continue;
        ssize_t r = recvfrom(s, buf, sizeof(buf) - 1, 0, (struct sockaddr *)&from, &fl);
        if (r > 0) {
            buf[r] = 0;
            int port = 0;
            if (sscanf(buf, "SAVERELAY %d", &port) == 1 && port > 0) {
                snprintf(out, outsz, "%s:%d", inet_ntoa(from.sin_addr), port);
                close(s);
                return 0;
            }
        }
    }
    close(s);
    return -1;
}
