#include "clock.h"

#include <stdlib.h>

clock_presentation_t *clock_create(ptp_clock_t *ptp, int offset_ms) {
    clock_presentation_t *clk = (clock_presentation_t *)calloc(1, sizeof(clock_presentation_t));
    if (!clk) return 0;
    clk->ptp = ptp;
    clk->offset_ms = offset_ms;
    return clk;
}

void clock_destroy(clock_presentation_t *clk) {
    if (!clk) return;
    free(clk);
}

int64_t clock_scheduled_time(clock_presentation_t *clk, int64_t packet_ptp_ts_ns) {
    if (!clk) return packet_ptp_ts_ns;
    return packet_ptp_ts_ns + (int64_t)clk->offset_ms * 1000000LL;
}

int64_t clock_now_ns(clock_presentation_t *clk) {
    if (!clk || !clk->ptp) return 0;
    return ptp_now_ns(clk->ptp);
}

int clock_is_due(clock_presentation_t *clk, int64_t scheduled_ns) {
    if (!clk) return 1;
    int64_t now = clock_now_ns(clk);
    return now >= scheduled_ns ? 1 : 0;
}

void clock_set_offset_ms(clock_presentation_t *clk, int offset_ms) {
    if (clk) clk->offset_ms = offset_ms;
}

int clock_get_offset_ms(clock_presentation_t *clk) {
    return clk ? clk->offset_ms : 0;
}
