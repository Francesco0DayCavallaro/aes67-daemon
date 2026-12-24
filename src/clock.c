#include "clock.h"
#include "log.h"

#include <stdlib.h>
#include <string.h>

clock_presentation_t *clock_create(ptp_clock_t *ptp, int offset_ms) {
    clock_presentation_t *clk = (clock_presentation_t *)calloc(1, sizeof(clock_presentation_t));
    if (!clk) return 0;
    clk->ptp = ptp;
    atomic_store(&clk->offset_ms, offset_ms);
    atomic_store(&clk->underruns, 0);
    atomic_store(&clk->jitter_events, 0);
    atomic_store(&clk->locked, 0);
    atomic_store(&clk->last_jitter_ns, 0);
    log_printf(LOG_INFO, "Presentation clock created: offset_ms=%d, ptp=%s",
               offset_ms, ptp ? "bound" : "none");
    return clk;
}

void clock_destroy(clock_presentation_t *clk) {
    if (!clk) return;
    free(clk);
}

int64_t clock_scheduled_time(clock_presentation_t *clk, int64_t packet_ptp_ts_ns) {
    if (!clk) return packet_ptp_ts_ns;
    int offset = atomic_load(&clk->offset_ms);
    /* t_riproduzione = timestamp_PTP_pacchetto + offset_ms; offset_ms puo' essere negativo. */
    return packet_ptp_ts_ns + (int64_t)offset * 1000000LL;
}

int64_t clock_now_ns(clock_presentation_t *clk) {
    if (!clk || !clk->ptp) return 0;
    int64_t t = ptp_now_ns(clk->ptp);
    /* Refresh the lock state from PTP on every read. */
    int locked = ptp_is_synchronized(clk->ptp) ? 1 : 0;
    atomic_store(&clk->locked, locked);
    return t;
}

int clock_is_due(clock_presentation_t *clk, int64_t scheduled_ns) {
    if (!clk) return 1;
    int64_t now = clock_now_ns(clk);
    return now >= scheduled_ns ? 1 : 0;
}

void clock_set_offset_ms(clock_presentation_t *clk, int offset_ms) {
    if (!clk) return;
    int prev = atomic_load(&clk->offset_ms);
    atomic_store(&clk->offset_ms, offset_ms);
    if (prev != offset_ms) {
        log_printf(LOG_INFO, "Presentation clock offset_ms changed: %d -> %d",
                   prev, offset_ms);
    }
}

int clock_get_offset_ms(clock_presentation_t *clk) {
    return clk ? atomic_load(&clk->offset_ms) : 0;
}

size_t clock_underruns(clock_presentation_t *clk) {
    return clk ? atomic_load(&clk->underruns) : 0;
}

size_t clock_jitter_events(clock_presentation_t *clk) {
    return clk ? atomic_load(&clk->jitter_events) : 0;
}

int64_t clock_get_jitter_ns(clock_presentation_t *clk) {
    return clk ? atomic_load(&clk->last_jitter_ns) : 0;
}

int clock_is_locked(const clock_presentation_t *clk) {
    return clk ? atomic_load(&clk->locked) : 0;
}

void clock_mark_underrun(clock_presentation_t *clk) {
    if (!clk) return;
    atomic_fetch_add(&clk->underruns, 1);
    log_printf(LOG_WARN, "Presentation clock underrun (total=%zu)",
               atomic_load(&clk->underruns));
}

void clock_observe_jitter(clock_presentation_t *clk, int64_t deviation_ns) {
    if (!clk) return;
    int64_t d = deviation_ns;
    if (d < 0) d = -d;
    atomic_store(&clk->last_jitter_ns, deviation_ns);
    /* Soglia di jitter: 1 ms. Oltre, conta un evento di jitter. */
    if (d > 1000000LL) {
        atomic_fetch_add(&clk->jitter_events, 1);
        log_printf(LOG_DEBUG, "Presentation clock jitter event: deviation=%lld ns (total=%zu)",
                   (long long)deviation_ns, atomic_load(&clk->jitter_events));
    }
}
