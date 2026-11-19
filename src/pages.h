#ifndef AIRHOP_PAGES_H
#define AIRHOP_PAGES_H

/*
 * pages.h - the small mobile web pages the phone sees.
 * Only server-controlled text goes into these pages.
 */

/* PIN entry form. notice is shown above the form (may be NULL). */
void send_pin_page(int fd, const char *status, const char *notice,
                   int head_only);

/* 403 page for /file requests that have no valid token. */
void send_pin_required_page(int fd, int head_only);

/* 403 page shown after too many wrong PINs. */
void send_locked_page(int fd);

/* 303 See Other -> /file?t=<token> after a correct PIN. */
void send_unlock_redirect(int fd, const char *token);

#endif
