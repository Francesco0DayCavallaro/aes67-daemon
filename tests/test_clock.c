#include "clock.h"
#include "ptp.h"

#include <stdio.h>

static int g_tests_passed = 0;
static int g_tests_failed = 0;

#define TEST(name) printf("  TEST: %s ... ", name)
#define PASS() do { printf("PASS\n"); g_tests_passed++; } while (0)
#define FAIL(msg) do { printf("FAIL: %s\n", msg); g_tests_failed++; } while (0)
#define ASSERT(cond, msg) do { if (!(cond)) { FAIL(msg); return; } } while (0)

static void test_scheduled_time_negative_offset(void) {
    TEST("scheduled time with negative offset");
    ptp_clock_t *ptp = ptp_init("0.0.0.0", 0);
    clock_presentation_t *clk = clock_create(ptp, -5); /* -5 ms */

    int64_t packet_ts = 1000000000LL; /* 1 second in ns */
    int64_t scheduled = clock_scheduled_time(clk, packet_ts);
    /* offset_ms = -5 => -5,000,000 ns */
    ASSERT(scheduled == packet_ts - 5000000LL, "negative offset applied");

    clock_destroy(clk);
    ptp_shutdown(ptp);
    PASS();
}

static void test_scheduled_time_positive_offset(void) {
    TEST("scheduled time with positive offset");
    ptp_clock_t *ptp = ptp_init("0.0.0.0", 0);
    clock_presentation_t *clk = clock_create(ptp, 10); /* +10 ms */

    int64_t packet_ts = 1000000000LL;
    int64_t scheduled = clock_scheduled_time(clk, packet_ts);
    ASSERT(scheduled == packet_ts + 10000000LL, "positive offset applied");

    clock_destroy(clk);
    ptp_shutdown(ptp);
    PASS();
}

static void test_scheduled_time_zero_offset(void) {
    TEST("scheduled time with zero offset");
    ptp_clock_t *ptp = ptp_init("0.0.0.0", 0);
    clock_presentation_t *clk = clock_create(ptp, 0);

    int64_t packet_ts = 1234567890LL;
    int64_t scheduled = clock_scheduled_time(clk, packet_ts);
    ASSERT(scheduled == packet_ts, "zero offset unchanged");

    clock_destroy(clk);
    ptp_shutdown(ptp);
    PASS();
}

static void test_is_due(void) {
    TEST("clock_is_due");
    ptp_clock_t *ptp = ptp_init("0.0.0.0", 0);
    clock_presentation_t *clk = clock_create(ptp, 0);

    int64_t now = clock_now_ns(clk);
    /* A time in the past should be due */
    ASSERT(clock_is_due(clk, now - 1000000LL) == 1, "past is due");
    /* A time far in the future should not be due */
    ASSERT(clock_is_due(clk, now + 1000000000LL) == 0, "future is not due");

    clock_destroy(clk);
    ptp_shutdown(ptp);
    PASS();
}

static void test_set_get_offset(void) {
    TEST("set/get offset ms");
    ptp_clock_t *ptp = ptp_init("0.0.0.0", 0);
    clock_presentation_t *clk = clock_create(ptp, -5);
    ASSERT(clock_get_offset_ms(clk) == -5, "initial offset");

    clock_set_offset_ms(clk, 20);
    ASSERT(clock_get_offset_ms(clk) == 20, "updated offset");

    clock_destroy(clk);
    ptp_shutdown(ptp);
    PASS();
}

int main(void) {
    test_scheduled_time_negative_offset();
    test_scheduled_time_positive_offset();
    test_scheduled_time_zero_offset();
    test_is_due();
    test_set_get_offset();

    printf("\n=== Results: %d passed, %d failed ===\n", g_tests_passed, g_tests_failed);
    return g_tests_failed > 0 ? 1 : 0;
}
