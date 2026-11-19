#include "pages.h"
#include "http.h"

#include <stdio.h>

/* Shared top of every page: mobile viewport + simple card styling. */
static const char PAGE_HEAD[] =
    "<!DOCTYPE html><html lang=\"en\"><head>"
    "<meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
    "<title>AIR-HOP</title><style>"
    "body{margin:0;min-height:100vh;display:flex;align-items:center;"
    "justify-content:center;background:#f4f1ea;color:#222;"
    "font-family:system-ui,-apple-system,sans-serif}"
    ".card{box-sizing:border-box;background:#fff;width:min(90vw,360px);padding:28px 24px;"
    "border-radius:18px;box-shadow:0 6px 24px rgba(0,0,0,.08);text-align:center}"
    "pre{margin:0;font-size:1.1rem;line-height:1.2}"
    "h1{margin:6px 0 4px;font-size:1.6rem;letter-spacing:.08em}"
    "p{color:#555;line-height:1.4}"
    "input{width:100%;box-sizing:border-box;padding:12px;font-size:2rem;"
    "letter-spacing:.5em;text-align:center;border:2px solid #ccc;border-radius:12px}"
    "input:focus{outline:none;border-color:#222}"
    "button,a.btn{display:block;width:100%;box-sizing:border-box;margin-top:16px;"
    "padding:14px;font-size:1.1rem;border:0;border-radius:12px;background:#222;"
    "color:#fff;text-decoration:none}"
    ".notice{color:#b00020;font-weight:600}"
    "</style></head><body><div class=\"card\">"
    "<pre>(\\_/)\n( o.o)\n / >#</pre><h1>AIR-HOP</h1>";

static const char PAGE_TAIL[] = "</div></body></html>";

static void send_page(int fd, const char *status, const char *extra_headers,
                      const char *content, int head_only) {
    char html[4096];
    int n = snprintf(html, sizeof(html), "%s%s%s", PAGE_HEAD, content, PAGE_TAIL);

    if (n > 0 && (size_t)n < sizeof(html))
        send_html(fd, status, extra_headers, html, head_only);
    else
        send_error(fd, "500 Internal Server Error", "Page too large.\n");
}

void send_pin_page(int fd, const char *status, const char *notice,
                   int head_only) {
    char content[1024];

    snprintf(content, sizeof(content),
        "<p>Enter the 4-digit PIN shown on the sender's terminal.</p>"
        "%s%s%s"
        "<form method=\"post\" action=\"/unlock\">"
        "<input name=\"pin\" type=\"text\" inputmode=\"numeric\" "
        "pattern=\"[0-9]{4}\" maxlength=\"4\" autocomplete=\"one-time-code\" "
        "required autofocus aria-label=\"PIN\">"
        "<button type=\"submit\">Unlock download</button>"
        "</form>"
        "<p style=\"font-size:.85rem\">The download starts as soon as the PIN "
        "is accepted.</p>",
        notice ? "<p class=\"notice\">" : "",
        notice ? notice : "",
        notice ? "</p>" : "");

    send_page(fd, status, NULL, content, head_only);
}

void send_pin_required_page(int fd, int head_only) {
    send_page(fd, "403 Forbidden", NULL,
        "<p class=\"notice\">This download is PIN-protected.</p>"
        "<a class=\"btn\" href=\"/\">Enter PIN</a>",
        head_only);
}

void send_locked_page(int fd) {
    send_page(fd, "403 Forbidden", NULL,
        "<p class=\"notice\">Too many wrong PINs.</p>"
        "<p>This sharing session has been closed. "
        "Ask the sender to start a new one.</p>",
        0);
}

void send_unlock_redirect(int fd, const char *token) {
    char location[128];
    char content[512];

    snprintf(location, sizeof(location), "Location: /file?t=%s\r\n", token);
    snprintf(content, sizeof(content),
        "<p>PIN accepted.</p>"
        "<a class=\"btn\" href=\"/file?t=%s\">Download file</a>", token);

    send_page(fd, "303 See Other", location, content, 0);
}
