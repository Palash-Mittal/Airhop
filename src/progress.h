#ifndef AIRHOP_PROGRESS_H
#define AIRHOP_PROGRESS_H

/*
 * progress.h - the AIR-HOP bunny progress display.
 *
 *   hop_start()   print the bunny banner once
 *   hop_update()  redraw one status line with '\r' (at most ~10x/second)
 *   hop_finish()  final line + celebration, or a clean failure message
 *
 * When stdout is not a terminal (output redirected to a file), plain
 * lines are printed at 25% steps instead of the animation.
 */

#include <sys/types.h>
#include <time.h>

typedef enum {
    HOP_SUCCESS,
    HOP_FAILED,
    HOP_CANCELLED
} hop_result;

typedef struct {
    off_t total;
    off_t sent;
    int tty;                      /* stdout is a terminal            */
    struct timespec start;        /* when the transfer began         */
    struct timespec last_draw;    /* for throttling redraws          */
    struct timespec speed_mark;   /* start of current speed sample   */
    off_t speed_mark_bytes;
    double speed;                 /* smoothed bytes/second, 0 = n/a  */
    int last_len;                 /* length of the last drawn line   */
    int last_quarter;             /* non-tty: last 25% step printed  */
} hop_progress;

void hop_start(hop_progress *p, const char *filename, off_t total);
void hop_update(hop_progress *p, off_t sent);
void hop_finish(hop_progress *p, hop_result result);

#endif
