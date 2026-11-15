
#define _POSIX_C_SOURCE 200809L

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
#include <netinet/in.h>
#include <arpa/inet.h>
#include <libgen.h>

#define BUFFER_SIZE 8192
#define DEFAULT_PORT 8080

static volatile sig_atomic_t stop_server = 0;
static int server_fd = -1;
static int client_fd = -1;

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

void send_error(int fd, const char *status,
                const char *message) {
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

int main(int argc, char *argv[]) {
    if (argc < 2 || argc > 3) {
        fprintf(stderr,
                "Usage: %s <filepath> [port]\n", argv[0]);
        return 1;
    }

    int port = DEFAULT_PORT;

    if (argc == 3) {
        char *end = NULL;
        errno = 0;
        long value = strtol(argv[2], &end, 10);

        if (errno || end == argv[2] || *end != '\0' ||
            value < 1024 || value > 65535) {
            fprintf(stderr, "Invalid port number.\n");
            return 1;
        }

        port = (int)value;
    }

    /* Extract the original filename from the given path. */
    char filename_copy[PATH_MAX];

    if (strlen(argv[1]) >= sizeof(filename_copy)) {
        fprintf(stderr, "File path is too long.\n");
        return 1;
    }

    strcpy(filename_copy, argv[1]);

    char *base = basename(filename_copy);
    char filename[PATH_MAX];

    if (strlen(base) >= sizeof(filename)) {
        fprintf(stderr, "Filename is too long.\n");
        return 1;
    }

    strcpy(filename, base);
    make_safe_filename(filename);

    /* Open and validate the file. */
    int file_fd = open(argv[1], O_RDONLY);

    if (file_fd < 0) {
        perror("Cannot open file");
        return 1;
    }

    struct stat info;

    if (fstat(file_fd, &info) < 0 ||
        !S_ISREG(info.st_mode) || info.st_size < 0) {
        fprintf(stderr, "Path must be a regular file.\n");
        close(file_fd);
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
        close(file_fd);
        return 1;
    }

    int reuse = 1;

    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR,
                   &reuse, sizeof(reuse)) < 0) {
        perror("setsockopt");
        close(server_fd);
        close(file_fd);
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
        close(file_fd);
        return 1;
    }

    if (listen(server_fd, 5) < 0) {
        perror("listen");
        close(server_fd);
        close(file_fd);
        return 1;
    }

    printf("Air-Hop server listening on port %d\n", port);
    fflush(stdout);

    /* Accept one HTTP request. */
    while (!stop_server) {
        client_fd = accept(server_fd, NULL, NULL);

        if (client_fd < 0) {
            if (stop_server)
                break;

            if (errno == EINTR)
                continue;

            perror("accept");
            break;
        }

        char request[BUFFER_SIZE];
        size_t used = 0;

        while (used < sizeof(request) - 1) {
            ssize_t n = recv(
                client_fd, request + used,
                sizeof(request) - 1 - used, 0
            );

            if (n < 0 && errno == EINTR)
                continue;

            if (n <= 0)
                break;

            used += (size_t)n;
            request[used] = '\0';

            if (strstr(request, "\r\n\r\n") != NULL)
                break;
        }

        request[used] = '\0';

        char method[16] = {0};
        char path[256] = {0};
        char version[16] = {0};

        int fields = sscanf(
            request, "%15s %255s %15s",
            method, path, version
        );

        if (fields != 3 ||
            strcmp(method, "GET") != 0 ||
            strncmp(version, "HTTP/", 5) != 0) {

            send_error(client_fd, "400 Bad Request",
                       "Invalid HTTP request.\n");

        } else if (strcmp(path, "/file") != 0) {

            send_error(client_fd, "404 Not Found",
                       "File endpoint not found.\n");

        } else {
            char header[PATH_MAX + 512];

            int n = snprintf(
                header, sizeof(header),
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: application/octet-stream\r\n"
                "Content-Length: %lld\r\n"
                "Content-Disposition: attachment; "
                "filename=\"%s\"\r\n"
                "Connection: close\r\n\r\n",
                (long long)info.st_size,
                filename
            );

            if (n > 0 && (size_t)n < sizeof(header) &&
                send_all(client_fd, header, (size_t)n) == 0) {

                if (lseek(file_fd, 0, SEEK_SET) >= 0) {
                    char buffer[BUFFER_SIZE];
                    ssize_t bytes;

                    while (!stop_server &&
                           (bytes = read(file_fd, buffer,
                                         sizeof(buffer))) > 0) {
                        if (send_all(client_fd, buffer,
                                     (size_t)bytes) < 0) {
                            break;
                        }
                    }

                    if (bytes < 0)
                        perror("read");
                }
            }
        }

        close(client_fd);
        client_fd = -1;

        /* This starter version handles one request per run. */
        break;
    }

    if (client_fd >= 0)
        close(client_fd);

    if (server_fd >= 0)
        close(server_fd);

    close(file_fd);

    printf("Air-Hop server stopped.\n");
    return 0;
}
