#ifndef CLOCK_H
#define CLOCK_H

#include <stdint.h>
#include "ptp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    ptp_clock_t *ptp;
    int offset_ms; /* negative latency offset; negative = anticipate */
} clock_presentation_t;

/* Create presentation clock bound to a PTP clock. */
clock_presentation_t *clock_create(ptp_clock_t *ptp, int offset_ms);

/* Destroy. */
void clock_destroy(clock_presentation_t *clk);

/* Given a packet's PTP timestamp (nanoseconds), compute the absolute
 * presentation time. If offset_ms is negative, the packet is scheduled
 * earlier than its nominal time (negative latency). Returns the target
 * presentation time in nanoseconds (same timebase as ptp_now_ns). */
int64_t clock_scheduled_time(clock_presentation_t *clk, int64_t packet_ptp_ts_ns);

/* Get current PTP time (nanoseconds). */
int64_t clock_now_ns(clock_presentation_t *clk);

/* Check if a packet should be played now: returns 1 if now >= scheduled_time. */
int clock_is_due(clock_presentation_t *clk, int64_t scheduled_ns);

/* Set the negative-latency offset (ms). */
void clock_set_offset_ms(clock_presentation_t *clk, int offset_ms);

/* Get current offset (ms). */
int clock_get_offset_ms(clock_presentation_t *clk);

#ifdef __cplusplus
}
#endif

#endif /* CLOCK_H */
