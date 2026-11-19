#include "auth.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/random.h>

/* Fallback for very old kernels without the getrandom() system call. */
static int read_urandom(unsigned char *p, size_t len) {
    int fd = open("/dev/urandom", O_RDONLY);

    if (fd < 0)
        return -1;

    while (len > 0) {
        ssize_t n = read(fd, p, len);

        if (n < 0 && errno == EINTR)
            continue;

        if (n <= 0) {
            close(fd);
            return -1;
        }

        p += n;
        len -= (size_t)n;
    }

    close(fd);
    return 0;
}

int secure_random_bytes(void *buf, size_t len) {
    unsigned char *p = buf;

    while (len > 0) {
        ssize_t n = getrandom(p, len, 0);

        if (n < 0 && errno == EINTR)
            continue;

        if (n < 0 && errno == ENOSYS)
            return read_urandom(p, len);

        if (n <= 0)
            return -1;

        p += n;
        len -= (size_t)n;
    }

    return 0;
}

int generate_pin(char pin[PIN_LENGTH + 1]) {
    uint16_t r;

    /*
     * Rejection sampling: a 16-bit number is 0..65535. Using r % 10000
     * directly would make 0000-5535 slightly more likely than the rest,
     * so we discard 60000..65535 and draw again. 60000 is the largest
     * multiple of 10000 that fits, so every PIN is equally likely.
     */
    do {
        if (secure_random_bytes(&r, sizeof(r)) < 0)
            return -1;
    } while (r >= 60000);

    snprintf(pin, PIN_LENGTH + 1, "%04u", (unsigned)(r % 10000));
    return 0;
}

int generate_token(char token[TOKEN_HEX_LENGTH + 1]) {
    unsigned char raw[TOKEN_HEX_LENGTH / 2];
    static const char hex[] = "0123456789abcdef";

    if (secure_random_bytes(raw, sizeof(raw)) < 0)
        return -1;

    for (size_t i = 0; i < sizeof(raw); i++) {
        token[2 * i]     = hex[raw[i] >> 4];
        token[2 * i + 1] = hex[raw[i] & 0x0f];
    }

    token[TOKEN_HEX_LENGTH] = '\0';
    return 0;
}

int constant_time_equals(const char *a, const char *b) {
    size_t len_a = strlen(a);
    size_t len_b = strlen(b);

    if (len_a != len_b)
        return 0;   /* the length is not secret: PINs are always 4 digits */

    unsigned char diff = 0;

    for (size_t i = 0; i < len_a; i++)
        diff |= (unsigned char)(a[i] ^ b[i]);

    return diff == 0;
}
