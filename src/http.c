#include "http.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <ctype.h>
#include <sys/types.h>
#include <sys/socket.h>

int send_all(int fd, const void *data, size_t length) {
    const char *p = data;

    while (length > 0) {
        ssize_t n = send(fd, p, length, 0);

        if (n < 0 && errno == EINTR)
            continue;

        if (n <= 0)
            return -1;

        p += n;
        length -= (size_t)n;
    }

    return 0;
}

void send_error(int fd, const char *status, const char *message) {
    char response[512];

    int n = snprintf(
        response, sizeof(response),
        "HTTP/1.1 %s\r\n"
        "Content-Type: text/plain; charset=utf-8\r\n"
        "Content-Length: %zu\r\n"
        "Connection: close\r\n\r\n%s",
        status, strlen(message), message
    );

    if (n > 0 && (size_t)n < sizeof(response))
        send_all(fd, response, (size_t)n);
}

void send_html(int fd, const char *status, const char *extra_headers,
               const char *html, int head_only) {
    char header[1024];
    size_t body_len = strlen(html);

    int n = snprintf(
        header, sizeof(header),
        "HTTP/1.1 %s\r\n"
        "Content-Type: text/html; charset=utf-8\r\n"
        "Content-Length: %zu\r\n"
        "Cache-Control: no-store\r\n"   /* never cache PIN pages */
        "%s"
        "Connection: close\r\n\r\n",
        status, body_len, extra_headers ? extra_headers : ""
    );

    if (n <= 0 || (size_t)n >= sizeof(header))
        return;

    if (send_all(fd, header, (size_t)n) < 0 || head_only)
        return;

    send_all(fd, html, body_len);
}

/* Parse a Content-Length value: digits only, no sign, no overflow. */
static long parse_content_length(const char *value) {
    while (*value == ' ' || *value == '\t')
        value++;

    if (!isdigit((unsigned char)*value))
        return -2;

    char *end = NULL;
    errno = 0;
    long n = strtol(value, &end, 10);

    while (*end == ' ' || *end == '\t')
        end++;

    if (errno || (*end != '\r' && *end != '\0'))
        return -2;

    return n;
}

int http_read_request(int fd, http_request *req) {
    char buf[HTTP_REQUEST_BUFFER];
    size_t used = 0;
    char *header_end = NULL;

    memset(req, 0, sizeof(*req));
    req->content_length = -1;

    /* 1. Read until the blank line that ends the headers (or buffer full). */
    while (used < sizeof(buf) - 1) {
        ssize_t n = recv(fd, buf + used, sizeof(buf) - 1 - used, 0);

        if (n < 0 && errno == EINTR)
            continue;

        if (n <= 0)          /* closed, error, or SO_RCVTIMEO expired */
            break;

        used += (size_t)n;
        buf[used] = '\0';

        if ((header_end = strstr(buf, "\r\n\r\n")) != NULL)
            break;
    }

    buf[used] = '\0';

    if (used == 0)
        return HTTP_ERR_CLOSED;

    /* 2. Request line: METHOD TARGET VERSION */
    char target[256] = {0};

    if (sscanf(buf, "%15s %255s %15s",
               req->method, target, req->version) != 3)
        return HTTP_ERR_BAD;

    if (strncmp(req->version, "HTTP/", 5) != 0 || target[0] != '/')
        return HTTP_ERR_BAD;

    /* Split "/file?t=abc" into path "/file" and query "t=abc". */
    char *question = strchr(target, '?');

    if (question != NULL) {
        *question = '\0';
        snprintf(req->query, sizeof(req->query), "%s", question + 1);
    }

    snprintf(req->path, sizeof(req->path), "%s", target);

    /* 3. Headers we care about: Content-Length and Transfer-Encoding. */
    char *line = strstr(buf, "\r\n");
    char *headers_stop = header_end ? header_end : buf + used;

    while (line != NULL && line < headers_stop) {
        line += 2;

        if (strncasecmp(line, "Content-Length:", 15) == 0) {
            long value = parse_content_length(line + 15);

            /* Reject bad or conflicting duplicate values. */
            if (value < 0 ||
                (req->content_length >= 0 && req->content_length != value))
                return HTTP_ERR_BAD;

            req->content_length = value;
        } else if (strncasecmp(line, "Transfer-Encoding:", 18) == 0) {
            return HTTP_ERR_BAD;   /* chunked bodies are not supported */
        }

        line = strstr(line, "\r\n");
    }

    /* 4. Only POST requests carry a body we read. */
    if (strcmp(req->method, "POST") != 0)
        return HTTP_OK;

    if (header_end == NULL)
        return HTTP_ERR_BAD;   /* headers never finished */

    if (req->content_length < 0)
        return HTTP_ERR_NO_LENGTH;

    if (req->content_length > HTTP_MAX_BODY)
        return HTTP_ERR_TOO_LARGE;

    size_t wanted = (size_t)req->content_length;
    char *body_start = header_end + 4;
    size_t already = used - (size_t)(body_start - buf);

    if (already > wanted)
        already = wanted;   /* ignore anything after the body */

    memcpy(req->body, body_start, already);
    req->body_len = already;

    /* The rest of the body may arrive in later packets. */
    while (req->body_len < wanted) {
        ssize_t n = recv(fd, req->body + req->body_len,
                         wanted - req->body_len, 0);

        if (n < 0 && errno == EINTR)
            continue;

        if (n <= 0)
            return HTTP_ERR_BAD;

        req->body_len += (size_t)n;
    }

    req->body[req->body_len] = '\0';
    return HTTP_OK;
}

static int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Decode src[0..len) ("+" = space, "%41" = 'A') into out. */
static int url_decode(const char *src, size_t len, char *out, size_t out_size) {
    size_t o = 0;

    for (size_t i = 0; i < len; i++) {
        int c = (unsigned char)src[i];

        if (c == '+') {
            c = ' ';
        } else if (c == '%') {
            if (i + 2 >= len)
                return -1;   /* "%" must be followed by two characters */

            int hi = hex_value(src[i + 1]);
            int lo = hex_value(src[i + 2]);

            if (hi < 0 || lo < 0)
                return -1;

            c = hi * 16 + lo;
            i += 2;
        }

        if (c == 0 || o + 1 >= out_size)
            return -1;   /* embedded NUL or value too long */

        out[o++] = (char)c;
    }

    out[o] = '\0';
    return 0;
}

int http_get_param(const char *params, const char *key,
                   char *out, size_t out_size) {
    size_t key_len = strlen(key);
    const char *p = params;

    while (p != NULL && *p != '\0') {
        const char *amp = strchr(p, '&');
        size_t pair_len = amp ? (size_t)(amp - p) : strlen(p);
        const char *eq = memchr(p, '=', pair_len);

        if (eq != NULL && (size_t)(eq - p) == key_len &&
            strncmp(p, key, key_len) == 0) {
            const char *value = eq + 1;
            size_t value_len = pair_len - key_len - 1;
            return url_decode(value, value_len, out, out_size);
        }

        p = amp ? amp + 1 : NULL;
    }

    return -1;
}
