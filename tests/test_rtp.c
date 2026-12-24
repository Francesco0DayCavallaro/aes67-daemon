#include "rtp.h"

#include <stdio.h>
#include <string.h>

static int g_tests_passed = 0;
static int g_tests_failed = 0;

#define TEST(name) printf("  TEST: %s ... ", name)
#define PASS() do { printf("PASS\n"); g_tests_passed++; } while (0)
#define FAIL(msg) do { printf("FAIL: %s\n", msg); g_tests_failed++; } while (0)
#define ASSERT(cond, msg) do { if (!(cond)) { FAIL(msg); return; } } while (0)

static void test_header_encode_decode(void) {
    TEST("header encode/decode");
    rtp_header_t h = rtp_header_create(98, 1, 1234, 0x12345678, 0xDEADBEEF);
    uint8_t buf[12];
    rtp_header_encode(&h, buf);
    rtp_header_t h2;
    ASSERT(rtp_header_decode(buf, 12, &h2) == 0, "decode ok");
    ASSERT(h2.v_px_cc == h.v_px_cc, "v_px_cc");
    ASSERT(h2.m_pt == h.m_pt, "m_pt");
    ASSERT(h2.sequence == h.sequence, "sequence");
    ASSERT(h2.timestamp == h.timestamp, "timestamp");
    ASSERT(h2.ssrc == h.ssrc, "ssrc");
    ASSERT(rtp_marker(&h2) == 1, "marker");
    ASSERT(rtp_payload_type(&h2) == 98, "payload_type");
    PASS();
}

static void test_packet_roundtrip(void) {
    TEST("packet roundtrip");
    rtp_header_t h = rtp_header_create(98, 0, 1, 1000, 0x12345678);
    uint8_t payload[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05};
    rtp_packet_t pkt;
    pkt.header = h;
    pkt.payload = payload;
    pkt.payload_len = sizeof(payload);

    uint8_t out[MAX_RTP_PACKET_SIZE];
    size_t n = rtp_packet_encode(&pkt, out, sizeof(out));
    ASSERT(n == 12 + 6, "encode size");

    rtp_packet_t pkt2;
    ASSERT(rtp_packet_decode(out, n, &pkt2) == 0, "decode ok");
    ASSERT(pkt2.header.sequence == 1, "sequence");
    ASSERT(pkt2.header.timestamp == 1000, "timestamp");
    ASSERT(pkt2.header.ssrc == 0x12345678, "ssrc");
    ASSERT(pkt2.payload_len == 6, "payload len");
    ASSERT(memcmp(pkt2.payload, payload, 6) == 0, "payload data");
    rtp_packet_free(&pkt2);
    PASS();
}

static void test_24bit_samples(void) {
    TEST("24-bit sample conversion");
    int32_t samples[] = {0x7FFFFF, -0x800000, 0x123456, -0x123456, 0, 12345};
    size_t frame_count = sizeof(samples) / sizeof(samples[0]);

    uint8_t payload[256];
    size_t n = rtp_payload_from_samples(samples, frame_count, payload, sizeof(payload));
    ASSERT(n == frame_count * 3, "payload size");

    int32_t out[16];
    size_t read = rtp_samples_from_payload(payload, n, out, 16);
    ASSERT(read == frame_count, "read count");
    for (size_t i = 0; i < frame_count; i++) {
        ASSERT(out[i] == samples[i], "sample roundtrip");
    }
    PASS();
}

static void test_invalid_decode(void) {
    TEST("invalid decode rejects short buffer");
    rtp_header_t h;
    ASSERT(rtp_header_decode((const uint8_t *)"hi", 2, &h) != 0, "short header rejected");

    rtp_packet_t pkt;
    ASSERT(rtp_packet_decode((const uint8_t *)"hi", 2, &pkt) != 0, "short packet rejected");
    PASS();
}

int main(void) {
    test_header_encode_decode();
    test_packet_roundtrip();
    test_24bit_samples();
    test_invalid_decode();

    printf("\n=== Results: %d passed, %d failed ===\n", g_tests_passed, g_tests_failed);
    return g_tests_failed > 0 ? 1 : 0;
}
