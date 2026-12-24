#include "rtcp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_tests_passed = 0;
static int g_tests_failed = 0;

#define TEST(name) printf("  TEST: %s ... ", name)
#define PASS() do { printf("PASS\n"); g_tests_passed++; } while (0)
#define FAIL(msg) do { printf("FAIL: %s\n", msg); g_tests_failed++; } while (0)
#define ASSERT(cond, msg) do { if (!(cond)) { FAIL(msg); return; } } while (0)

static void test_sr_encode_decode(void) {
    TEST("SR encode/decode");
    rtcp_report_block_t block = {0};
    block.ssrc = 0x87654321;
    block.fraction_lost = 0;
    block.cumulative_lost = 0;
    block.extended_high_seq = 200;
    block.jitter = 10;
    block.lsr = 0;
    block.dlsr = 0;

    rtcp_sr_t *sr = rtcp_sr_create(0x12345678, 0x123456789ABCDEF0ULL, 0x1000, 100, 10000);
    rtcp_sr_add_report(sr, &block);

    uint8_t buf[256];
    size_t n = rtcp_sr_encode(sr, buf, sizeof(buf));
    ASSERT(n > 0, "encode produced bytes");

    rtcp_sr_t *sr2 = (rtcp_sr_t *)calloc(1, sizeof(rtcp_sr_t));
    ASSERT(sr2 != 0, "sr2 alloc");
    ASSERT(rtcp_sr_decode(buf, n, sr2) == 0, "decode ok");
    ASSERT(sr2->ssrc == 0x12345678, "ssrc");
    ASSERT(sr2->ntp_timestamp == 0x123456789ABCDEF0ULL, "ntp");
    ASSERT(sr2->rtp_timestamp == 0x1000, "rtp_ts");
    ASSERT(sr2->sender_packet_count == 100, "packet count");
    ASSERT(sr2->report_count == 1, "report count");
    ASSERT(sr2->reports[0].ssrc == 0x87654321, "report ssrc");

    rtcp_sr_free(sr);
    rtcp_sr_free(sr2);
    PASS();
}

static void test_rr_encode_decode(void) {
    TEST("RR encode/decode");
    rtcp_report_block_t block = {0};
    block.ssrc = 0x87654321;
    block.fraction_lost = 1;
    block.cumulative_lost = 5;
    block.extended_high_seq = 200;
    block.jitter = 10;
    block.lsr = 0x12345678;
    block.dlsr = 1000;

    rtcp_rr_t *rr = rtcp_rr_create(0x12345678);
    rtcp_rr_add_report(rr, &block);

    uint8_t buf[256];
    size_t n = rtcp_rr_encode(rr, buf, sizeof(buf));
    ASSERT(n > 0, "encode produced bytes");

    rtcp_rr_t *rr2 = (rtcp_rr_t *)calloc(1, sizeof(rtcp_rr_t));
    ASSERT(rr2 != 0, "rr2 alloc");
    ASSERT(rtcp_rr_decode(buf, n, rr2) == 0, "decode ok");
    ASSERT(rr2->ssrc == 0x12345678, "ssrc");
    ASSERT(rr2->report_count == 1, "report count");
    ASSERT(rr2->reports[0].cumulative_lost == 5, "cumulative lost");

    rtcp_rr_free(rr);
    rtcp_rr_free(rr2);
    PASS();
}

static void test_sdes_encode(void) {
    TEST("SDES encode");
    rtcp_sdes_t *sdes = rtcp_sdes_create(0x12345678, "test@aes67.local", "AES67-Daemon/0.1");
    ASSERT(sdes != 0, "create");
    ASSERT(sdes->chunk_count == 1, "chunk count");

    uint8_t buf[256];
    size_t n = rtcp_sdes_encode(sdes, buf, sizeof(buf));
    ASSERT(n > 0, "encode produced bytes");

    rtcp_sdes_free(sdes);
    PASS();
}

static void test_ntp_conversion(void) {
    TEST("NTP now + conversion");
    uint64_t ntp = ntp_now();
    ASSERT(ntp > 0, "ntp > 0");
    double s = ntp_to_seconds(ntp);
    ASSERT(s > 1e9, "ntp seconds plausible (>1970)");
    PASS();
}

static void test_rtcp_interval(void) {
    TEST("rtcp_interval minimum");
    double t = rtcp_interval(10, 2, 1, 100.0, 1000000.0);
    ASSERT(t >= 5.0, "interval >= 5s minimum");
    PASS();
}

int main(void) {
    test_sr_encode_decode();
    test_rr_encode_decode();
    test_sdes_encode();
    test_ntp_conversion();
    test_rtcp_interval();

    printf("\n=== Results: %d passed, %d failed ===\n", g_tests_passed, g_tests_failed);
    return g_tests_failed > 0 ? 1 : 0;
}
