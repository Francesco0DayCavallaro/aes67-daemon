#ifndef RTCP_H
#define RTCP_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RTCP_SR 200
#define RTCP_RR 201
#define RTCP_SDES 202
#define RTCP_BYE 203

typedef struct {
    uint8_t v_p_rc;   /* V(2) | P(1) | RC(5) */
    uint8_t packet_type;
    uint16_t length;  /* in 32-bit words minus 1 */
} rtcp_header_t;

typedef struct {
    uint32_t ssrc;
    uint8_t fraction_lost;
    int32_t cumulative_lost;   /* 24-bit signed */
    uint32_t extended_high_seq;
    uint32_t jitter;
    uint32_t lsr;
    uint32_t dlsr;
} rtcp_report_block_t;

typedef struct {
    rtcp_header_t header;
    uint32_t ssrc;
    uint64_t ntp_timestamp;
    uint32_t rtp_timestamp;
    uint32_t sender_packet_count;
    uint32_t sender_octet_count;
    rtcp_report_block_t *reports;
    size_t report_count;
} rtcp_sr_t;

typedef struct {
    rtcp_header_t header;
    uint32_t ssrc;
    rtcp_report_block_t *reports;
    size_t report_count;
} rtcp_rr_t;

typedef struct {
    uint8_t sdes_type;
    uint8_t *data;
    size_t data_len;
} rtcp_sdes_item_t;

typedef struct {
    uint32_t ssrc;
    rtcp_sdes_item_t *items;
    size_t item_count;
} rtcp_sdes_chunk_t;

typedef struct {
    rtcp_header_t header;
    rtcp_sdes_chunk_t *chunks;
    size_t chunk_count;
} rtcp_sdes_t;

/* Create */
rtcp_sr_t *rtcp_sr_create(uint32_t ssrc, uint64_t ntp_ts, uint32_t rtp_ts,
                          uint32_t packet_count, uint32_t octet_count);
rtcp_rr_t *rtcp_rr_create(uint32_t ssrc);
rtcp_sdes_t *rtcp_sdes_create(uint32_t ssrc, const char *cname, const char *tool);

/* Add report block */
void rtcp_sr_add_report(rtcp_sr_t *sr, const rtcp_report_block_t *block);
void rtcp_rr_add_report(rtcp_rr_t *rr, const rtcp_report_block_t *block);

/* Encode to buffer. Returns bytes written, 0 if buffer too small. */
size_t rtcp_sr_encode(const rtcp_sr_t *sr, uint8_t *out, size_t out_len);
size_t rtcp_rr_encode(const rtcp_rr_t *rr, uint8_t *out, size_t out_len);
size_t rtcp_sdes_encode(const rtcp_sdes_t *sdes, uint8_t *out, size_t out_len);

/* Decode from buffer. Returns 0 on success, -1 on error. */
int rtcp_sr_decode(const uint8_t *in, size_t len, rtcp_sr_t *sr);
int rtcp_rr_decode(const uint8_t *in, size_t len, rtcp_rr_t *rr);

/* RTCP BYE (RFC 3550 Section 6.6) */
typedef struct {
    rtcp_header_t header;
    uint32_t *ssrcs;
    size_t ssrc_count;
    char *reason;
} rtcp_bye_t;

rtcp_bye_t *rtcp_bye_create(uint32_t ssrc, const char *reason);
size_t rtcp_bye_encode(const rtcp_bye_t *bye, uint8_t *out, size_t out_len);
int rtcp_bye_decode(const uint8_t *in, size_t len, rtcp_bye_t *bye);
void rtcp_bye_free(rtcp_bye_t *bye);

/* Free */
void rtcp_sr_free(rtcp_sr_t *sr);
void rtcp_rr_free(rtcp_rr_t *rr);
void rtcp_sdes_free(rtcp_sdes_t *sdes);

/* NTP helpers */
uint64_t ntp_now(void);
double ntp_to_seconds(uint64_t ntp);

/* RTCP transmission interval (RFC 3550 Section 6.2) */
double rtcp_interval(uint32_t members, uint32_t senders, int we_sent,
                     double avg_rtcp_size, double bandwidth);

#ifdef __cplusplus
}
#endif

#endif /* RTCP_H */
