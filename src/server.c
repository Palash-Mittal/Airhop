#define _POSIX_C_SOURCE 200809L

/*
 * server.c - AIR-HOP HTTP server: argument handling, socket setup,
 * the accept loop, request routing and file streaming.
 *
 * Usage: airhop-server [--pin] [--notify-fd N] [--] <filepath> [port]
 *
 *   --pin           protect the download with a random 4-digit PIN
 *   --notify-fd N   once ready, write "READY <pin|-> <sha256>\n" to fd N
 *                   and close it (used by scripts/airhop to wait for
 *                   start-up and to receive the PIN and hash through a pipe)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <ctype.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/ioctl.h>
#include <linux/sockios.h>   /* SIOCOUTQ */
#include <time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <libgen.h>

#include "http.h"
#include "auth.h"
#include "pages.h"
#include "progress.h"
#include "hash.h"

#define BUFFER_SIZE 8192
#define DEFAULT_PORT 8080
#define RECV_TIMEOUT_SEC 5    /* max wait for a client to send its request */
#define SEND_TIMEOUT_SEC 30   /* max wait for a stalled client during download */
#define DRAIN_TIMEOUT_SEC 30  /* max wait for the phone to acknowledge the tail */

static volatile sig_atomic_t stop_server = 0;
static int server_fd = -1;
static int client_fd = -1;

/* Everything that belongs to one sharing session. */
struct share_session {
    int file_fd;
    off_t file_size;
    const char *filename;          /* already made header-safe */
    char sha256[SHA256_HEX_LENGTH + 1];

    int pin_enabled;
    char pin[PIN_LENGTH + 1];
    char token[TOKEN_HEX_LENGTH + 1];
    int token_issued;
    int failed_attempts;

    int transfer_completed;
    int locked;                    /* too many wrong PINs */
};

void handle_signal(int sig) {
    (void)sig;
    stop_server = 1;

    if (server_fd >= 0) {
        close(server_fd);
        server_fd = -1;
    }

    if (client_fd >= 0) {
        close(client_fd);
        client_fd = -1;
    }
}

/* Keep filenames safe for use inside an HTTP header. */
void make_safe_filename(char *name) {
    for (size_t i = 0; name[i] != '\0'; i++) {
        unsigned char c = (unsigned char)name[i];

        if (!isalnum(c) && c != '.' &&
            c != '-' && c != '_' && c != ' ') {
            name[i] = '_';
        }
    }

    if (name[0] == '\0' ||
        strcmp(name, ".") == 0 ||
        strcmp(name, "..") == 0) {
        strcpy(name, "download.bin");
    }
}

static void usage(const char *prog) {
    fprintf(stderr,
            "Usage: %s [--pin] [--notify-fd N] [--] <filepath> [port]\n",
            prog);
}

/*
 * Without timeouts, one idle connection (for example a browser that
 * opens a socket early and never uses it) would block this
 * one-client-at-a-time server forever.
 */
static void set_client_timeouts(int fd) {
    struct timeval rcv = { RECV_TIMEOUT_SEC, 0 };
    struct timeval snd = { SEND_TIMEOUT_SEC, 0 };

    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rcv, sizeof(rcv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &snd, sizeof(snd));
}

/*
 * Bytes we have written that the receiver has not acknowledged yet.
 * send() returns as soon as data is copied into the kernel's socket
 * buffer, which can hold several MB, so "written" alone would show
 * 100% while the phone is still downloading. SIOCOUTQ (Linux) reports
 * the bytes still queued (unsent + unacknowledged) in that buffer.
 */
static off_t unacked_bytes(int fd) {
    int queued = 0;

    if (ioctl(fd, SIOCOUTQ, &queued) == 0 && queued > 0)
        return (off_t)queued;

    return 0;
}

/*
 * After the last write, wait until the receiver has acknowledged every
 * byte. Returns 1 if delivery is confirmed, 0 if the client vanished
 * or stopped reading.
 */
static int wait_for_delivery(int fd, hop_progress *progress, off_t total) {
    struct timespec pause = { 0, 50 * 1000 * 1000 };   /* 50 ms */
    int max_polls = DRAIN_TIMEOUT_SEC * 20;
    off_t queued;

    while (!stop_server && (queued = unacked_bytes(fd)) > 0 && max_polls-- > 0) {
        hop_update(progress, total - queued);
        nanosleep(&pause, NULL);
    }

    if (stop_server || unacked_bytes(fd) > 0)
        return 0;

    /* A reset connection empties the queue too, so check for errors. */
    int err = 0;
    socklen_t len = sizeof(err);

    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0)
        return 0;

    return 1;
}

/* Send the 200 header and (for GET) stream the file body. */
static void serve_file(int fd, struct share_session *s, int is_get) {
    char header[PATH_MAX + 512];

    int n = snprintf(
        header, sizeof(header),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/octet-stream\r\n"
        "Content-Length: %lld\r\n"
        "Content-Disposition: attachment; "
        "filename=\"%s\"\r\n"
        "X-AirHop-SHA256: %s\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n\r\n",
        (long long)s->file_size,
        s->filename,
        s->sha256
    );

    if (n <= 0 || (size_t)n >= sizeof(header) ||
        send_all(fd, header, (size_t)n) < 0)
        return;

    /* Only stream file body and exit if it was a GET request */
    if (!is_get)
        return;

    if (lseek(s->file_fd, 0, SEEK_SET) < 0) {
        perror("lseek");
        return;
    }

    char buffer[BUFFER_SIZE];
    off_t total_sent = 0;
    int read_failed = 0;
    hop_progress progress;

    hop_start(&progress, s->filename, s->file_size);

    /*
     * Stop at the size we promised in Content-Length, even if the file
     * grew after the server started.
     */
    while (!stop_server && total_sent < s->file_size) {
        size_t want = sizeof(buffer);
        off_t remaining = s->file_size - total_sent;

        if ((off_t)want > remaining)
            want = (size_t)remaining;

        ssize_t bytes = read(s->file_fd, buffer, want);

        if (bytes < 0 && errno == EINTR)
            continue;

        if (bytes < 0) {
            read_failed = 1;
            break;
        }

        if (bytes == 0)
            break;   /* file shrank while being shared */

        if (send_all(fd, buffer, (size_t)bytes) < 0)
            break;   /* phone disconnected or send timed out */

        total_sent += bytes;
        hop_update(&progress, total_sent - unacked_bytes(fd));
    }

    if (total_sent == s->file_size &&
        wait_for_delivery(fd, &progress, s->file_size)) {
        hop_finish(&progress, HOP_SUCCESS);
        s->transfer_completed = 1;
        return;
    }

    progress.sent = total_sent - unacked_bytes(fd);
    hop_finish(&progress, stop_server ? HOP_CANCELLED : HOP_FAILED);

    if (read_failed)
        perror("read");

    if (!stop_server) {
        printf("Waiting for a new request...\n");
        fflush(stdout);
    }
}

/* POST /unlock: check the PIN from the form body. */
static void handle_unlock(int fd, struct share_session *s,
                          const http_request *req) {
    char entered[16];

    if (http_get_param(req->body, "pin", entered, sizeof(entered)) == 0 &&
        constant_time_equals(entered, s->pin)) {

        /* One token per session; re-entering the PIN reuses it. */
        if (!s->token_issued) {
            if (generate_token(s->token) < 0) {
                send_error(fd, "500 Internal Server Error",
                           "Could not create download token.\n");
                return;
            }
            s->token_issued = 1;
        }

        printf("[ SECURITY ] Correct PIN entered. Download unlocked.\n");
        fflush(stdout);
        send_unlock_redirect(fd, s->token);
        return;
    }

    s->failed_attempts++;
    int left = MAX_PIN_ATTEMPTS - s->failed_attempts;

    printf("[ SECURITY ] Wrong PIN (attempt %d of %d).\n",
           s->failed_attempts, MAX_PIN_ATTEMPTS);

    if (left <= 0) {
        printf("[ SECURITY ] Too many wrong PINs. Closing this session.\n");
        fflush(stdout);
        send_locked_page(fd);
        s->locked = 1;
        return;
    }

    fflush(stdout);

    char notice[64];
    snprintf(notice, sizeof(notice), "Incorrect PIN. %d attempt%s left.",
             left, left == 1 ? "" : "s");
    send_pin_page(fd, "403 Forbidden", notice, 0);
}

/* Does this /file request carry the token issued after a correct PIN? */
static int has_valid_token(const struct share_session *s,
                           const http_request *req) {
    char token[TOKEN_HEX_LENGTH + 1];

    if (!s->token_issued)
        return 0;

    if (http_get_param(req->query, "t", token, sizeof(token)) < 0)
        return 0;

    return constant_time_equals(token, s->token);
}

/* Read one request from the client and send exactly one response. */
static void handle_client(int fd, struct share_session *s) {
    http_request req;
    int rc = http_read_request(fd, &req);

    switch (rc) {
    case HTTP_OK:
        break;
    case HTTP_ERR_CLOSED:
        return;   /* idle or empty connection: nothing to answer */
    case HTTP_ERR_NO_LENGTH:
        send_error(fd, "411 Length Required", "Content-Length required.\n");
        return;
    case HTTP_ERR_TOO_LARGE:
        send_error(fd, "413 Content Too Large", "Request body too large.\n");
        return;
    default:
        send_error(fd, "400 Bad Request", "Invalid HTTP request.\n");
        return;
    }

    int is_get  = (strcmp(req.method, "GET") == 0);
    int is_head = (strcmp(req.method, "HEAD") == 0);
    int is_post = (strcmp(req.method, "POST") == 0);

    /* Without --pin: exactly the original behaviour. */
    if (!s->pin_enabled) {
        if (!is_get && !is_head) {
            send_error(fd, "400 Bad Request", "Invalid HTTP request.\n");
        } else if (strcmp(req.path, "/file") != 0) {
            /* Ignore browser /favicon.ico requests without killing the server */
            send_error(fd, "404 Not Found", "File endpoint not found.\n");
        } else {
            serve_file(fd, s, is_get);
        }
        return;
    }

    /* With --pin. */
    if (!is_get && !is_head && !is_post) {
        send_error(fd, "400 Bad Request", "Invalid HTTP request.\n");
    } else if (strcmp(req.path, "/") == 0 ||
               (strcmp(req.path, "/unlock") == 0 && !is_post)) {
        send_pin_page(fd, "200 OK", NULL, is_head);
    } else if (strcmp(req.path, "/unlock") == 0) {
        handle_unlock(fd, s, &req);
    } else if (strcmp(req.path, "/file") == 0 && !is_post) {
        if (has_valid_token(s, &req))
            serve_file(fd, s, is_get);
        else
            send_pin_required_page(fd, is_head);
    } else if (is_post) {
        send_error(fd, "405 Method Not Allowed", "Method not allowed.\n");
    } else {
        send_error(fd, "404 Not Found", "File endpoint not found.\n");
    }
}

int main(int argc, char *argv[]) {
    struct share_session session;
    memset(&session, 0, sizeof(session));
    session.file_fd = -1;

    int notify_fd = -1;
    int argi = 1;

    /* Options come first: --pin, --notify-fd N, and "--" to end them. */
    while (argi < argc && strncmp(argv[argi], "--", 2) == 0) {
        if (strcmp(argv[argi], "--") == 0) {
            argi++;
            break;
        } else if (strcmp(argv[argi], "--pin") == 0) {
            session.pin_enabled = 1;
        } else if (strcmp(argv[argi], "--notify-fd") == 0 && argi + 1 < argc) {
            char *end = NULL;
            errno = 0;
            long value = strtol(argv[argi + 1], &end, 10);

            if (errno || end == argv[argi + 1] || *end != '\0' ||
                value < 3 || value > 1024 ||
                fcntl((int)value, F_GETFD) < 0) {
                fprintf(stderr, "Invalid --notify-fd value.\n");
                return 1;
            }

            notify_fd = (int)value;
            fcntl(notify_fd, F_SETFD, FD_CLOEXEC);   /* keep it from children */
            argi++;
        } else {
            usage(argv[0]);
            return 1;
        }

        argi++;
    }

    int positional = argc - argi;

    if (positional < 1 || positional > 2) {
        usage(argv[0]);
        return 1;
    }

    const char *filepath = argv[argi];
    int port = DEFAULT_PORT;

    if (positional == 2) {
        const char *port_arg = argv[argi + 1];
        char *end = NULL;
        errno = 0;
        long value = strtol(port_arg, &end, 10);

        if (errno || end == port_arg || *end != '\0' ||
            value < 1024 || value > 65535) {
            fprintf(stderr, "Invalid port number.\n");
            return 1;
        }

        port = (int)value;
    }

    /* Extract the original filename from the given path. */
    char filename_copy[PATH_MAX];

    if (strlen(filepath) >= sizeof(filename_copy)) {
        fprintf(stderr, "File path is too long.\n");
        return 1;
    }

    strcpy(filename_copy, filepath);

    char *base = basename(filename_copy);
    char filename[PATH_MAX];

    if (strlen(base) >= sizeof(filename)) {
        fprintf(stderr, "Filename is too long.\n");
        return 1;
    }

    strcpy(filename, base);
    make_safe_filename(filename);
    session.filename = filename;

    /* Open and validate the file. */
    /* O_CLOEXEC: the sha256sum child gets the file only via dup2(). */
    session.file_fd = open(filepath, O_RDONLY | O_CLOEXEC);

    if (session.file_fd < 0) {
        perror("Cannot open file");
        return 1;
    }

    struct stat info;

    if (fstat(session.file_fd, &info) < 0 ||
        !S_ISREG(info.st_mode) || info.st_size < 0) {
        fprintf(stderr, "Path must be a regular file.\n");
        close(session.file_fd);
        return 1;
    }

    session.file_size = info.st_size;

    /* A fresh PIN for every sharing session. */
    if (session.pin_enabled && generate_pin(session.pin) < 0) {
        fprintf(stderr, "Could not generate a secure PIN.\n");
        close(session.file_fd);
        return 1;
    }

    /* Install signal handlers. */
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_signal;
    sigemptyset(&sa.sa_mask);

    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    /* Create the TCP server socket. */
    server_fd = socket(AF_INET, SOCK_STREAM, 0);

    if (server_fd < 0) {
        perror("socket");
        close(session.file_fd);
        return 1;
    }

    fcntl(server_fd, F_SETFD, FD_CLOEXEC);   /* not inherited by sha256sum */

    int reuse = 1;

    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR,
                   &reuse, sizeof(reuse)) < 0) {
        perror("setsockopt");
        close(server_fd);
        close(session.file_fd);
        return 1;
    }

    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));

    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons((unsigned short)port);

    if (bind(server_fd, (struct sockaddr *)&address,
             sizeof(address)) < 0) {
        perror("bind");
        close(server_fd);
        close(session.file_fd);
        return 1;
    }

    if (listen(server_fd, 5) < 0) {
        perror("listen");
        close(server_fd);
        close(session.file_fd);
        return 1;
    }

    printf("Air-Hop server listening on port %d...\n", port);

    /*
     * Hash after listen(): a busy port fails immediately instead of after
     * hashing a large file. Early connections simply wait in the backlog.
     */
    printf("[ AIR-HOP ] Calculating SHA256 of '%s'...\n", session.filename);
    fflush(stdout);

    if (compute_sha256_fd(session.file_fd, session.sha256) < 0) {
        if (!stop_server)
            fprintf(stderr, "Could not calculate SHA256 (is sha256sum installed?).\n");
        if (server_fd >= 0)
            close(server_fd);
        close(session.file_fd);
        return 1;
    }

    if (notify_fd >= 0) {
        /* Tell scripts/airhop we are ready, plus the PIN and hash. */
        char msg[128];
        int len = snprintf(msg, sizeof(msg), "READY %s %s\n",
                           session.pin_enabled ? session.pin : "-",
                           session.sha256);

        if (write(notify_fd, msg, (size_t)len) != len)
            perror("notify-fd");

        close(notify_fd);
    } else {
        /* Started by hand: show the hash (and PIN) ourselves. */
        printf("SHA256: %s\n", session.sha256);

        if (session.pin_enabled)
            printf("\nAIR-HOP SECURITY\n"
                   "Your session PIN: %s\n"
                   "Enter this PIN on your receiving device.\n\n",
                   session.pin);
        fflush(stdout);
    }

    /*
     * Accept requests until the file is delivered, the session is
     * locked by wrong PINs, or Ctrl+C is pressed.
     */
    while (!stop_server && !session.transfer_completed && !session.locked) {
        client_fd = accept(server_fd, NULL, NULL);

        if (client_fd < 0) {
            if (stop_server)
                break;

            if (errno == EINTR)
                continue;

            perror("accept");
            break;
        }

        set_client_timeouts(client_fd);
        handle_client(client_fd, &session);

        close(client_fd);
        client_fd = -1;
    }

    if (client_fd >= 0)
        close(client_fd);

    if (server_fd >= 0)
        close(server_fd);

    close(session.file_fd);

    printf("Air-Hop server stopped.\n");
    return session.locked ? 2 : 0;
}
