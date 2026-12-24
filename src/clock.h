#ifndef CLOCK_H
#define CLOCK_H

#include <stdint.h>
#include <stdatomic.h>
#include "ptp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    ptp_clock_t *ptp;
    _Atomic int offset_ms;      /* negative latency offset; negative = anticipate */
    _Atomic size_t underruns;   /* playback underrun events */
    _Atomic size_t jitter_events;/* scheduling jitter events (|deviation| > 1 ms) */
    _Atomic int locked;         /* PTP lock state: 1 = synchronized to master */
    _Atomic int64_t last_jitter_ns; /* ultimo scostamento osservato (ns) */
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

/* Get current PTP time (nanoseconds). Also refreshes the PTP lock state. */
int64_t clock_now_ns(clock_presentation_t *clk);

/* Check if a packet should be played now: returns 1 if now >= scheduled_time. */
int clock_is_due(clock_presentation_t *clk, int64_t scheduled_ns);

/* Set the negative-latency offset (ms). Thread-safe. */
void clock_set_offset_ms(clock_presentation_t *clk, int offset_ms);

/* Get current offset (ms). Thread-safe. */
int clock_get_offset_ms(clock_presentation_t *clk);

/* Playback underrun counter. */
size_t clock_underruns(clock_presentation_t *clk);

/* Jitter event counter (|deviation| > 1 ms). */
size_t clock_jitter_events(clock_presentation_t *clk);

/* Last observed scheduling deviation (nanoseconds). */
int64_t clock_get_jitter_ns(clock_presentation_t *clk);

/* PTP lock state: 1 = synchronized to master. */
int clock_is_locked(const clock_presentation_t *clk);

/* Mark a playback underrun (called by the playback path when it starves). */
void clock_mark_underrun(clock_presentation_t *clk);

/* Observe a scheduling deviation (nanoseconds) and update jitter state. */
void clock_observe_jitter(clock_presentation_t *clk, int64_t deviation_ns);

#ifdef __cplusplus
}
#endif

#endif /* CLOCK_H */
