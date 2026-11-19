#include "hash.h"

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>

int compute_sha256_fd(int fd, char out[SHA256_HEX_LENGTH + 1]) {
    int pipefd[2];

    if (lseek(fd, 0, SEEK_SET) < 0)
        return -1;

    if (pipe(pipefd) < 0)
        return -1;

    pid_t pid = fork();

    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return -1;
    }

    if (pid == 0) {
        /*
         * Child. Reading the file through stdin (instead of passing its
         * path) means odd filenames such as "-x" or names containing
         * newlines cannot confuse sha256sum or change its output format.
         */
        if (dup2(fd, STDIN_FILENO) < 0 ||
            dup2(pipefd[1], STDOUT_FILENO) < 0)
            _exit(127);

        close(pipefd[0]);
        close(pipefd[1]);

        execlp("sha256sum", "sha256sum", (char *)NULL);
        _exit(127);   /* only reached if exec failed */
    }

    /* Parent: we only read, so close our copy of the write end. */
    close(pipefd[1]);

    char buf[128];
    size_t used = 0;

    while (used < sizeof(buf) - 1) {
        ssize_t n = read(pipefd[0], buf + used, sizeof(buf) - 1 - used);

        if (n < 0 && errno == EINTR)
            continue;

        if (n <= 0)
            break;

        used += (size_t)n;
    }

    buf[used] = '\0';
    close(pipefd[0]);

    /* Reap the child so it does not stay behind as a zombie. */
    int status;

    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR)
            return -1;
    }

    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        return -1;

    /* Expected output: 64 lowercase hex digits, then "  -". */
    if (used < SHA256_HEX_LENGTH + 1 || buf[SHA256_HEX_LENGTH] != ' ')
        return -1;

    for (int i = 0; i < SHA256_HEX_LENGTH; i++) {
        if (!isxdigit((unsigned char)buf[i]))
            return -1;
        out[i] = (char)tolower((unsigned char)buf[i]);
    }

    out[SHA256_HEX_LENGTH] = '\0';

    /* The child moved the shared file offset to EOF; rewind it. */
    if (lseek(fd, 0, SEEK_SET) < 0)
        return -1;

    return 0;
}
