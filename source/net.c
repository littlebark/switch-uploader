#include "net.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>

#define IO_CHUNK 16384

static int wait_fd(int fd, short events, int timeout_ms)
{
    struct pollfd p;
    p.fd = fd;
    p.events = events;
    p.revents = 0;
    return poll(&p, 1, timeout_ms);
}

static int send_all(int fd, const void *data, size_t len, int timeout_ms)
{
    const u8 *p = (const u8 *)data;
    size_t off = 0;
    while (off < len) {
        int pr = wait_fd(fd, POLLOUT, timeout_ms);
        if (pr == 0)
            return -1;
        if (pr < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        ssize_t n = send(fd, p + off, len - off, 0);
        if (n > 0) {
            off += (size_t)n;
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
            continue;
        return -1;
    }
    return 0;
}

static int parse_url(const char *url, char *host, size_t hn, int *port, char *path, size_t pn,
                     char *err, size_t en)
{
    if (strncmp(url, "http://", 7) != 0) {
        snprintf(err, en, "URL must start with http://");
        return -1;
    }
    const char *p = url + 7;
    const char *slash = strchr(p, '/');
    const char *hostend = slash ? slash : p + strlen(p);
    const char *colon = NULL;
    for (const char *q = p; q < hostend; q++) {
        if (*q == ':')
            colon = q;
    }
    int hostlen = (int)((colon ? colon : hostend) - p);
    if (hostlen <= 0 || (size_t)hostlen >= hn) {
        snprintf(err, en, "Bad host in URL");
        return -1;
    }
    memcpy(host, p, (size_t)hostlen);
    host[hostlen] = '\0';
    *port = colon ? atoi(colon + 1) : 80;
    if (*port <= 0 || *port > 65535) {
        snprintf(err, en, "Bad port in URL");
        return -1;
    }
    if (slash)
        snprintf(path, pn, "%s", slash);
    else
        snprintf(path, pn, "/");
    return 0;
}

static int resolve_host(const char *host, struct in_addr *out)
{
    if (inet_aton(host, out))
        return 0;
    struct hostent *he = gethostbyname(host);
    if (!he || !he->h_addr_list || !he->h_addr_list[0])
        return -1;
    memcpy(out, he->h_addr_list[0], 4);
    return 0;
}

static int drain_response(int fd, char *hdr, size_t hsz, int *code)
{
    int got_code = 0;
    size_t len = 0;
    hdr[0] = '\0';
    for (int round = 0; round < 64; round++) {
        int tmo = got_code ? 800 : 30000;
        int pr = wait_fd(fd, POLLIN, tmo);
        if (pr <= 0)
            break;
        if (len + 1 >= hsz)
            break;
        ssize_t n = recv(fd, hdr + len, hsz - 1 - len, 0);
        if (n <= 0)
            break;
        len += (size_t)n;
        hdr[len] = '\0';
        if (!got_code) {
            char *nl = strchr(hdr, '\n');
            if (nl || len >= 12) {
                int c = 0;
                if (sscanf(hdr, "HTTP/%*s %d", &c) == 1 && c >= 100 && c <= 599) {
                    *code = c;
                    got_code = 1;
                } else {
                    break; /* not an HTTP response */
                }
            }
        }
    }
    return got_code ? 0 : -1;
}

int http_post_entry(const char *url, const char *content_type, const char *user_agent,
                    const char *file_name, const AlbumEntry *e, HttpResult *out)
{
    out->http = 0;
    out->err[0] = '\0';

    char host[128], path[256], err[128] = "";
    int port = 80;
    if (parse_url(url, host, sizeof host, &port, path, sizeof path, err, sizeof err) != 0) {
        snprintf(out->err, sizeof out->err, "%s", err);
        return -1;
    }

    struct in_addr addr;
    if (resolve_host(host, &addr) != 0) {
        snprintf(out->err, sizeof out->err, "Cannot resolve %.60s", host);
        return -1;
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        snprintf(out->err, sizeof out->err, "socket() failed (%d)", errno);
        return -1;
    }

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((u16)port);
    sa.sin_addr = addr;
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
        snprintf(out->err, sizeof out->err, "Connect to %.60s:%d failed (%d)", host, port, errno);
        close(fd);
        return -1;
    }

    char hdr[1024];
    int hn;
    if (port == 80) {
        hn = snprintf(hdr, sizeof hdr,
                      "POST %s HTTP/1.1\r\n"
                      "Host: %s\r\n"
                      "User-Agent: %s\r\n"
                      "Content-Type: %s\r\n"
                      "X-File-Name: %s\r\n"
                      "Content-Length: %llu\r\n"
                      "Connection: close\r\n\r\n",
                      path, host, user_agent, content_type, file_name,
                      (unsigned long long)e->size);
    } else {
        hn = snprintf(hdr, sizeof hdr,
                      "POST %s HTTP/1.1\r\n"
                      "Host: %s:%d\r\n"
                      "User-Agent: %s\r\n"
                      "Content-Type: %s\r\n"
                      "X-File-Name: %s\r\n"
                      "Content-Length: %llu\r\n"
                      "Connection: close\r\n\r\n",
                      path, host, port, user_agent, content_type, file_name,
                      (unsigned long long)e->size);
    }
    if (hn <= 0 || (size_t)hn >= sizeof hdr) {
        snprintf(out->err, sizeof out->err, "Request header too long");
        close(fd);
        return -1;
    }

    if (send_all(fd, hdr, (size_t)hn, 15000) != 0) {
        snprintf(out->err, sizeof out->err, "Send failed (header)");
        close(fd);
        return -1;
    }

    AFile af;
    if (afile_open(&af, e) != 0) {
        snprintf(out->err, sizeof out->err, "Cannot open %.80s", e->name);
        close(fd);
        return -1;
    }

    u8 *buf = (u8 *)malloc(IO_CHUNK);
    if (!buf) {
        afile_close(&af);
        snprintf(out->err, sizeof out->err, "Out of memory");
        close(fd);
        return -1;
    }
    u64 sent = 0;
    int fail = 0;
    for (;;) {
        size_t got = 0;
        if (afile_read(&af, buf, IO_CHUNK, &got) != 0) {
            snprintf(out->err, sizeof out->err, "Read failed at %llu bytes", (unsigned long long)sent);
            fail = 1;
            break;
        }
        if (got == 0)
            break;
        if (send_all(fd, buf, got, 20000) != 0) {
            snprintf(out->err, sizeof out->err, "Send failed at %llu/%llu bytes",
                     (unsigned long long)sent, (unsigned long long)e->size);
            fail = 1;
            break;
        }
        sent += got;
    }
    free(buf);
    afile_close(&af);
    if (fail) {
        close(fd);
        return -1;
    }

    char rhdr[512];
    int code = 0;
    int rrc = drain_response(fd, rhdr, sizeof rhdr, &code);
    close(fd);
    if (rrc != 0 || code == 0) {
        snprintf(out->err, sizeof out->err, "No valid HTTP response");
        return -1;
    }
    out->http = code;
    return 0;
}
