#include "progress.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define TRACK_WIDTH      20     /* cells the bunny can hop across        */
#define REDRAW_INTERVAL  0.10   /* seconds between redraws (anti-flicker) */
#define SPEED_INTERVAL   0.50   /* seconds per speed sample              */
#define FRAME_TIME       0.15   /* seconds per bunny animation frame     */

/*
 * Hop cycle: sit -> crouch -> leap -> land. Every frame is exactly
 * 7 columns wide, so the line length never jumps around.
 */
static const char *HOP_FRAMES[] = {
    "(='.'=)",
    "(=-.-=)",
    "(=^o^=)",
    "(='o'=)",
};
#define HOP_FRAME_COUNT 4

static const char *PARTY_FRAMES[] = {
    "    \\(=^.^=)/    ",
    "  * \\(=^o^=)/ *  ",
    " *  \\(=^.^=)/  * ",
    "*  .\\(=^o^=)/.  *",
};
#define PARTY_FRAME_COUNT 4

static double seconds_between(const struct timespec *a,
                              const struct timespec *b) {
    return (double)(b->tv_sec - a->tv_sec) +
           (double)(b->tv_nsec - a->tv_nsec) / 1e9;
}

static void format_size(double bytes, char *out, size_t size) {
    if (bytes < 1024.0)
        snprintf(out, size, "%.0f B", bytes);
    else if (bytes < 1024.0 * 1024.0)
        snprintf(out, size, "%.1f KB", bytes / 1024.0);
    else if (bytes < 1024.0 * 1024.0 * 1024.0)
        snprintf(out, size, "%.1f MB", bytes / (1024.0 * 1024.0));
    else
        snprintf(out, size, "%.2f GB", bytes / (1024.0 * 1024.0 * 1024.0));
}

static double ratio_of(const hop_progress *p) {
    if (p->total <= 0)
        return 1.0;

    double r = (double)p->sent / (double)p->total;
    return r > 1.0 ? 1.0 : r;
}

/* Never show 100% until every byte has actually been sent. */
static int percent_of(const hop_progress *p) {
    int percent = (int)(ratio_of(p) * 100.0);

    if (percent == 100 && p->sent < p->total)
        percent = 99;

    return percent;
}

/* Build and print the single status line, overwriting the previous one. */
static void draw_line(hop_progress *p, const char *bunny) {
    char line[160];
    char sent_str[32], total_str[32], speed_str[48] = "";
    int pos = (int)(ratio_of(p) * TRACK_WIDTH);
    int len = 0;

    line[len++] = '[';
    for (int i = 0; i < pos; i++)
        line[len++] = '=';

    memcpy(line + len, bunny, 7);
    len += 7;

    for (int i = pos; i < TRACK_WIDTH; i++)
        line[len++] = '.';
    line[len++] = ']';
    line[len] = '\0';

    format_size((double)p->sent, sent_str, sizeof(sent_str));
    format_size((double)p->total, total_str, sizeof(total_str));

    if (p->speed > 0.0) {
        char rate[32];
        format_size(p->speed, rate, sizeof(rate));
        snprintf(speed_str, sizeof(speed_str), "  %s/s", rate);
    }

    len += snprintf(line + len, sizeof(line) - (size_t)len,
                    " %3d%%  %s / %s%s",
                    percent_of(p), sent_str, total_str, speed_str);

    /* Pad with spaces if this line is shorter than the previous one. */
    int pad = p->last_len > len ? p->last_len - len : 0;

    printf("\r%s%*s", line, pad, "");
    fflush(stdout);
    p->last_len = len;
}

static const char *current_frame(const hop_progress *p) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);

    int index = (int)(seconds_between(&p->start, &now) / FRAME_TIME);
    return HOP_FRAMES[index % HOP_FRAME_COUNT];
}

void hop_start(hop_progress *p, const char *filename, off_t total) {
    char total_str[32];

    memset(p, 0, sizeof(*p));
    p->total = total;
    p->tty = isatty(STDOUT_FILENO);
    p->last_quarter = -1;

    clock_gettime(CLOCK_MONOTONIC, &p->start);
    p->speed_mark = p->start;
    p->last_draw = p->start;

    format_size((double)total, total_str, sizeof(total_str));

    printf("\n"
           "     (\\_/)\n"
           "     ( o.o)    AIR-HOP: HOPPING TO YOUR DEVICE!\n"
           "     / >[]     %s (%s)\n\n",
           filename, total_str);

    if (p->tty)
        draw_line(p, HOP_FRAMES[0]);

    fflush(stdout);
}

void hop_update(hop_progress *p, off_t sent) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);

    p->sent = sent;

    /* Smoothed speed: new sample every SPEED_INTERVAL seconds. */
    double dt = seconds_between(&p->speed_mark, &now);

    if (dt >= SPEED_INTERVAL) {
        double instant = (double)(sent - p->speed_mark_bytes) / dt;

        p->speed = (p->speed == 0.0) ? instant
                                     : 0.3 * instant + 0.7 * p->speed;
        p->speed_mark = now;
        p->speed_mark_bytes = sent;
    }

    if (!p->tty) {
        int quarter = percent_of(p) / 25;

        if (quarter > p->last_quarter && quarter < 4) {
            printf("Progress: %d%%\n", quarter * 25);
            fflush(stdout);
            p->last_quarter = quarter;
        }
        return;
    }

    /* Throttle: redrawing on every 8 KB chunk would flood the terminal. */
    if (seconds_between(&p->last_draw, &now) < REDRAW_INTERVAL)
        return;

    p->last_draw = now;
    draw_line(p, current_frame(p));
}

static void celebrate(void) {
    struct timespec pause = { 0, 120 * 1000 * 1000 };   /* 120 ms */

    for (int i = 0; i < 2 * PARTY_FRAME_COUNT; i++) {
        printf("\r     %s", PARTY_FRAMES[i % PARTY_FRAME_COUNT]);
        fflush(stdout);
        nanosleep(&pause, NULL);
    }

    printf("\r%40s\r", "");   /* clear the party line */
}

void hop_finish(hop_progress *p, hop_result result) {
    struct timespec now;
    char sent_str[32], total_str[32];

    clock_gettime(CLOCK_MONOTONIC, &now);
    double elapsed = seconds_between(&p->start, &now);

    format_size((double)p->sent, sent_str, sizeof(sent_str));
    format_size((double)p->total, total_str, sizeof(total_str));

    if (result == HOP_SUCCESS) {
        /* Final line: show the average speed for the whole transfer. */
        p->sent = p->total;

        if (elapsed >= 0.05)
            p->speed = (double)p->total / elapsed;

        if (p->tty) {
            draw_line(p, "(=^.^=)");
            printf("\n\n");
            celebrate();
        }

        char speed_str[32] = "";
        if (p->speed > 0.0)
            format_size(p->speed, speed_str, sizeof(speed_str));

        printf("      (\\_/)\n"
               "     (=^.^=)    [ SUCCESS ] HOP COMPLETE!\n"
               "     (\")_(\")    %s in %.2f s%s%s%s\n",
               total_str, elapsed,
               speed_str[0] ? " (" : "", speed_str, speed_str[0] ? "/s)" : "");
    } else {
        if (p->tty) {
            draw_line(p, "(=x.x=)");
            printf("\n");
        }

        if (result == HOP_CANCELLED)
            printf("[ STOPPED ] Hop cancelled at %d%% (%s of %s).\n",
                   percent_of(p), sent_str, total_str);
        else
            printf("[ FAILED ] Hop interrupted at %d%% (%s of %s).\n",
                   percent_of(p), sent_str, total_str);
    }

    fflush(stdout);
}
