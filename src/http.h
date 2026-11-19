#ifndef AIRHOP_HTTP_H
#define AIRHOP_HTTP_H

/*
 * http.h - small HTTP/1.1 helpers used by the AIR-HOP server.
 *
 * Only what AIR-HOP needs: reading one request per connection,
 * splitting the path from the query string, reading a small form
 * body, and sending complete responses. Every response is sent with
 * "Connection: close", so there is no keep-alive handling.
 */

#include <stddef.h>

#define HTTP_REQUEST_BUFFER 8192   /* max size of request line + headers */
#define HTTP_MAX_BODY       1024   /* max POST body we accept (PIN form)  */

typedef struct {
    char method[16];
    char path[256];               /* target before '?'           */
    char query[256];              /* target after '?' (or "")    */
    char version[16];
    long content_length;          /* -1 when the header is absent */
    char body[HTTP_MAX_BODY + 1]; /* NUL-terminated POST body     */
    size_t body_len;
} http_request;

/* Return values of http_read_request(). */
enum {
    HTTP_OK            =  0,
    HTTP_ERR_CLOSED    = -1,   /* client sent nothing / timed out      */
    HTTP_ERR_BAD       = -2,   /* malformed request -> 400             */
    HTTP_ERR_NO_LENGTH = -3,   /* POST without Content-Length -> 411   */
    HTTP_ERR_TOO_LARGE = -4    /* POST body over HTTP_MAX_BODY -> 413  */
};

/* Send every byte, retrying on partial sends and EINTR. 0 = ok, -1 = error. */
int send_all(int fd, const void *data, size_t length);

/* Plain-text error response (unchanged from the original server). */
void send_error(int fd, const char *status, const char *message);

/*
 * HTML response. extra_headers may be NULL or one or more complete
 * "Name: value\r\n" lines. When head_only is set (HEAD request) only
 * the headers are sent.
 */
void send_html(int fd, const char *status, const char *extra_headers,
               const char *html, int head_only);

/* Read and parse one request from fd. Returns one of the HTTP_* codes. */
int http_read_request(int fd, http_request *req);

/*
 * Look up key in an "a=1&b=2" string (query string or form body) and
 * URL-decode its value into out. Returns 0 if found and it fits,
 * -1 otherwise (missing, too long, bad %-escape, or embedded NUL).
 */
int http_get_param(const char *params, const char *key,
                   char *out, size_t out_size);

#endif
