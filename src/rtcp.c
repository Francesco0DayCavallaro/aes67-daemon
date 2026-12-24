#include "rtcp.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32)
#include <windows.h>
#endif

/* ---- Big-endian (network byte order) helpers ---- */

static void put_u16_be(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)((v >> 8) & 0xFF);
    p[1] = (uint8_t)(v & 0xFF);
}

static void put_u32_be(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xFF);
    p[1] = (uint8_t)((v >> 16) & 0xFF);
    p[2] = (uint8_t)((v >> 8) & 0xFF);
    p[3] = (uint8_t)(v & 0xFF);
}

static void put_u64_be(uint8_t *p, uint64_t v) {
    put_u32_be(p, (uint32_t)(v >> 32));
    put_u32_be(p + 4, (uint32_t)(v & 0xFFFFFFFFULL));
}

static uint16_t get_u16_be(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t get_u32_be(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint64_t get_u64_be(const uint8_t *p) {
    return ((uint64_t)get_u32_be(p) << 32) | (uint64_t)get_u32_be(p + 4);
}

static void rtcp_header_encode(const rtcp_header_t *h, uint8_t *out) {
    out[0] = h->v_p_rc;
    out[1] = h->packet_type;
    out[2] = (uint8_t)(h->length >> 8);
    out[3] = (uint8_t)(h->length & 0xFF);
}

static int rtcp_header_decode(const uint8_t *in, size_t len, rtcp_header_t *h) {
    if (len < 4) return -1;
    h->v_p_rc = in[0];
    h->packet_type = in[1];
    h->length = get_u16_be(in + 2);
    if ((h->v_p_rc >> 6) != 2) return -1;
    return 0;
}

rtcp_sr_t *rtcp_sr_create(uint32_t ssrc, uint64_t ntp_ts, uint32_t rtp_ts,
                          uint32_t packet_count, uint32_t octet_count) {
    rtcp_sr_t *sr = (rtcp_sr_t *)calloc(1, sizeof(rtcp_sr_t));
    if (!sr) return 0;
    sr->header.v_p_rc = (2 << 6);
    sr->header.packet_type = RTCP_SR;
    sr->header.length = 6; /* 28 bytes / 4 - 1 */
    sr->ssrc = ssrc;
    sr->ntp_timestamp = ntp_ts;
    sr->rtp_timestamp = rtp_ts;
    sr->sender_packet_count = packet_count;
    sr->sender_octet_count = octet_count;
    return sr;
}

rtcp_rr_t *rtcp_rr_create(uint32_t ssrc) {
    rtcp_rr_t *rr = (rtcp_rr_t *)calloc(1, sizeof(rtcp_rr_t));
    if (!rr) return 0;
    rr->header.v_p_rc = (2 << 6);
    rr->header.packet_type = RTCP_RR;
    rr->header.length = 1;
    rr->ssrc = ssrc;
    return rr;
}

rtcp_sdes_t *rtcp_sdes_create(uint32_t ssrc, const char *cname, const char *tool) {
    rtcp_sdes_t *sdes = (rtcp_sdes_t *)calloc(1, sizeof(rtcp_sdes_t));
    if (!sdes) return 0;
    sdes->header.v_p_rc = (2 << 6) | 1; /* 1 chunk */
    sdes->header.packet_type = RTCP_SDES;

    sdes->chunks = (rtcp_sdes_chunk_t *)calloc(1, sizeof(rtcp_sdes_chunk_t));
    if (!sdes->chunks) { free(sdes); return 0; }
    sdes->chunk_count = 1;
    sdes->chunks[0].ssrc = ssrc;

    size_t item_count = 0;
    if (cname) item_count++;
    if (tool) item_count++;
    item_count++; /* END item */
    sdes->chunks[0].items = (rtcp_sdes_item_t *)calloc(item_count, sizeof(rtcp_sdes_item_t));
    if (!sdes->chunks[0].items) { free(sdes->chunks); free(sdes); return 0; }

    size_t idx = 0;
    if (cname) {
        sdes->chunks[0].items[idx].sdes_type = 1; /* CNAME */
        size_t n = strlen(cname);
        if (n > 255) n = 255; /* SDES item length is a single byte */
        sdes->chunks[0].items[idx].data = (uint8_t *)malloc(n ? n : 1);
        if (!sdes->chunks[0].items[idx].data) { free(sdes->chunks[0].items); free(sdes->chunks); free(sdes); return 0; }
        memcpy(sdes->chunks[0].items[idx].data, cname, n);
        sdes->chunks[0].items[idx].data_len = n;
        idx++;
    }
    if (tool) {
        sdes->chunks[0].items[idx].sdes_type = 6; /* TOOL */
        size_t n = strlen(tool);
        if (n > 255) n = 255; /* SDES item length is a single byte */
        sdes->chunks[0].items[idx].data = (uint8_t *)malloc(n ? n : 1);
        if (!sdes->chunks[0].items[idx].data) { free(sdes->chunks[0].items[idx-1].data); free(sdes->chunks[0].items); free(sdes->chunks); free(sdes); return 0; }
        memcpy(sdes->chunks[0].items[idx].data, tool, n);
        sdes->chunks[0].items[idx].data_len = n;
        idx++;
    }
    sdes->chunks[0].items[idx].sdes_type = 0; /* END */
    sdes->chunks[0].items[idx].data = 0;
    sdes->chunks[0].items[idx].data_len = 0;
    sdes->chunks[0].item_count = item_count;

    return sdes;
}

void rtcp_sr_add_report(rtcp_sr_t *sr, const rtcp_report_block_t *block) {
    if (!sr || !block) return;
    rtcp_report_block_t *reports = (rtcp_report_block_t *)realloc(sr->reports,
                                                                   (sr->report_count + 1) * sizeof(rtcp_report_block_t));
    if (!reports) return;
    sr->reports = reports;
    sr->reports[sr->report_count] = *block;
    sr->report_count++;
    sr->header.v_p_rc = (2 << 6) | (uint8_t)(sr->report_count & 0x1F);
    sr->header.length = 6 + (uint16_t)(sr->report_count * 6);
}

void rtcp_rr_add_report(rtcp_rr_t *rr, const rtcp_report_block_t *block) {
    if (!rr || !block) return;
    rtcp_report_block_t *reports = (rtcp_report_block_t *)realloc(rr->reports,
                                                                  (rr->report_count + 1) * sizeof(rtcp_report_block_t));
    if (!reports) return;
    rr->reports = reports;
    rr->reports[rr->report_count] = *block;
    rr->report_count++;
    rr->header.length = 1 + (uint16_t)(rr->report_count * 6);
    rr->header.v_p_rc = (2 << 6) | (uint8_t)(rr->report_count & 0x1F);
}

size_t rtcp_sr_encode(const rtcp_sr_t *sr, uint8_t *out, size_t out_len) {
    if (!sr || !out) return 0;
    size_t needed = 4 + 4 + 8 + 4 + 4 + 4 + sr->report_count * 24;
    if (out_len < needed) return 0;
    rtcp_header_encode(&sr->header, out);
    size_t pos = 4;
    put_u32_be(out + pos, sr->ssrc); pos += 4;
    put_u64_be(out + pos, sr->ntp_timestamp); pos += 8;
    put_u32_be(out + pos, sr->rtp_timestamp); pos += 4;
    put_u32_be(out + pos, sr->sender_packet_count); pos += 4;
    put_u32_be(out + pos, sr->sender_octet_count); pos += 4;
    for (size_t i = 0; i < sr->report_count; i++) {
        const rtcp_report_block_t *r = &sr->reports[i];
        put_u32_be(out + pos, r->ssrc); pos += 4;
        out[pos++] = r->fraction_lost;
        uint32_t lost = (uint32_t)r->cumulative_lost;
        out[pos++] = (uint8_t)((lost >> 16) & 0xFF);
        out[pos++] = (uint8_t)((lost >> 8) & 0xFF);
        out[pos++] = (uint8_t)(lost & 0xFF);
        put_u32_be(out + pos, r->extended_high_seq); pos += 4;
        put_u32_be(out + pos, r->jitter); pos += 4;
        put_u32_be(out + pos, r->lsr); pos += 4;
        put_u32_be(out + pos, r->dlsr); pos += 4;
    }
    return pos;
}

size_t rtcp_rr_encode(const rtcp_rr_t *rr, uint8_t *out, size_t out_len) {
    if (!rr || !out) return 0;
    size_t needed = 4 + 4 + rr->report_count * 24;
    if (out_len < needed) return 0;
    rtcp_header_encode(&rr->header, out);
    size_t pos = 4;
    put_u32_be(out + pos, rr->ssrc); pos += 4;
    for (size_t i = 0; i < rr->report_count; i++) {
        const rtcp_report_block_t *r = &rr->reports[i];
        put_u32_be(out + pos, r->ssrc); pos += 4;
        out[pos++] = r->fraction_lost;
        uint32_t lost = (uint32_t)r->cumulative_lost;
        out[pos++] = (uint8_t)((lost >> 16) & 0xFF);
        out[pos++] = (uint8_t)((lost >> 8) & 0xFF);
        out[pos++] = (uint8_t)(lost & 0xFF);
        put_u32_be(out + pos, r->extended_high_seq); pos += 4;
        put_u32_be(out + pos, r->jitter); pos += 4;
        put_u32_be(out + pos, r->lsr); pos += 4;
        put_u32_be(out + pos, r->dlsr); pos += 4;
    }
    return pos;
}

size_t rtcp_sdes_encode(const rtcp_sdes_t *sdes, uint8_t *out, size_t out_len) {
    if (!sdes || !out) return 0;
    if (out_len < 4) return 0;
    rtcp_header_encode(&sdes->header, out);
    size_t pos = 4;
    for (size_t c = 0; c < sdes->chunk_count; c++) {
        const rtcp_sdes_chunk_t *chunk = &sdes->chunks[c];
        if (pos + 4 > out_len) return 0;
        put_u32_be(out + pos, chunk->ssrc); pos += 4;
        for (size_t i = 0; i < chunk->item_count; i++) {
            const rtcp_sdes_item_t *item = &chunk->items[i];
            if (item->data_len > 255) return 0; /* SDES item length is a single byte */
            if (pos + 2 + item->data_len > out_len) return 0;
            out[pos++] = item->sdes_type;
            out[pos++] = (uint8_t)item->data_len;
            memcpy(out + pos, item->data, item->data_len); pos += item->data_len;
            /* pad to 32-bit */
            size_t pad = (4 - ((2 + item->data_len) % 4)) % 4;
            if (pos + pad > out_len) return 0;
            memset(out + pos, 0, pad); pos += pad;
        }
    }
    /* Update header length field (32-bit words minus 1, network byte order). */
    uint16_t length = (uint16_t)((pos / 4) - 1);
    out[2] = (uint8_t)(length >> 8);
    out[3] = (uint8_t)(length & 0xFF);
    return pos;
}

/* Decode helpers that free any pre-populated reports on failure. */
static void rtcp_sr_reset(rtcp_sr_t *sr) {
    free(sr->reports);
    sr->reports = 0;
    sr->report_count = 0;
}

static void rtcp_rr_reset(rtcp_rr_t *rr) {
    free(rr->reports);
    rr->reports = 0;
    rr->report_count = 0;
}

int rtcp_sr_decode(const uint8_t *in, size_t len, rtcp_sr_t *sr) {
    if (!in || !sr) return -1;
    rtcp_sr_reset(sr);
    if (len < 28) return -1;
    if (rtcp_header_decode(in, len, &sr->header) != 0) return -1;
    if (sr->header.packet_type != RTCP_SR) return -1;
    size_t pos = 4;
    sr->ssrc = get_u32_be(in + pos); pos += 4;
    sr->ntp_timestamp = get_u64_be(in + pos); pos += 8;
    sr->rtp_timestamp = get_u32_be(in + pos); pos += 4;
    sr->sender_packet_count = get_u32_be(in + pos); pos += 4;
    sr->sender_octet_count = get_u32_be(in + pos); pos += 4;
    uint8_t rc = sr->header.v_p_rc & 0x1F;
    sr->report_count = rc;
    if (rc > 0) {
        sr->reports = (rtcp_report_block_t *)calloc(rc, sizeof(rtcp_report_block_t));
        if (!sr->reports) return -1;
        for (uint8_t i = 0; i < rc; i++) {
            if (pos + 24 > len) { free(sr->reports); sr->reports = 0; sr->report_count = 0; return -1; }
            rtcp_report_block_t *r = &sr->reports[i];
            r->ssrc = get_u32_be(in + pos); pos += 4;
            r->fraction_lost = in[pos++];
            uint32_t lost = ((uint32_t)in[pos] << 16) | ((uint32_t)in[pos + 1] << 8) | in[pos + 2];
            pos += 3;
            r->cumulative_lost = (int32_t)(lost << 8) >> 8; /* sign extend */
            r->extended_high_seq = get_u32_be(in + pos); pos += 4;
            r->jitter = get_u32_be(in + pos); pos += 4;
            r->lsr = get_u32_be(in + pos); pos += 4;
            r->dlsr = get_u32_be(in + pos); pos += 4;
        }
    }
    return 0;
}

int rtcp_rr_decode(const uint8_t *in, size_t len, rtcp_rr_t *rr) {
    if (!in || !rr) return -1;
    rtcp_rr_reset(rr);
    if (len < 8) return -1;
    if (rtcp_header_decode(in, len, &rr->header) != 0) return -1;
    if (rr->header.packet_type != RTCP_RR) return -1;
    size_t pos = 4;
    rr->ssrc = get_u32_be(in + pos); pos += 4;
    uint8_t rc = rr->header.v_p_rc & 0x1F;
    rr->report_count = rc;
    if (rc > 0) {
        rr->reports = (rtcp_report_block_t *)calloc(rc, sizeof(rtcp_report_block_t));
        if (!rr->reports) return -1;
        for (uint8_t i = 0; i < rc; i++) {
            if (pos + 24 > len) { free(rr->reports); rr->reports = 0; rr->report_count = 0; return -1; }
            rtcp_report_block_t *r = &rr->reports[i];
            r->ssrc = get_u32_be(in + pos); pos += 4;
            r->fraction_lost = in[pos++];
            uint32_t lost = ((uint32_t)in[pos] << 16) | ((uint32_t)in[pos + 1] << 8) | in[pos + 2];
            pos += 3;
            r->cumulative_lost = (int32_t)(lost << 8) >> 8;
            r->extended_high_seq = get_u32_be(in + pos); pos += 4;
            r->jitter = get_u32_be(in + pos); pos += 4;
            r->lsr = get_u32_be(in + pos); pos += 4;
            r->dlsr = get_u32_be(in + pos); pos += 4;
        }
    }
    return 0;
}

/* ---- RTCP BYE (RFC 3550 Section 6.6) ---- */

rtcp_bye_t *rtcp_bye_create(uint32_t ssrc, const char *reason) {
    rtcp_bye_t *bye = (rtcp_bye_t *)calloc(1, sizeof(rtcp_bye_t));
    if (!bye) return 0;
    bye->ssrcs = (uint32_t *)malloc(sizeof(uint32_t));
    if (!bye->ssrcs) { free(bye); return 0; }
    bye->ssrcs[0] = ssrc;
    bye->ssrc_count = 1;
    bye->header.v_p_rc = (2 << 6) | 1; /* one SSRC */
    bye->header.packet_type = RTCP_BYE;
    bye->header.length = 0; /* updated at encode time */
    if (reason && reason[0] != '\0') {
        size_t n = strlen(reason);
        if (n > 255) n = 255; /* reason length is a single byte */
        bye->reason = (char *)malloc(n + 1);
        if (!bye->reason) { free(bye->ssrcs); free(bye); return 0; }
        memcpy(bye->reason, reason, n);
        bye->reason[n] = '\0';
    }
    return bye;
}

size_t rtcp_bye_encode(const rtcp_bye_t *bye, uint8_t *out, size_t out_len) {
    if (!bye || !out) return 0;
    size_t needed = 4 + bye->ssrc_count * 4;
    if (bye->reason) needed += 1 + strlen(bye->reason);
    needed = (needed + 3) & ~3ULL; /* pad to 32-bit */
    if (out_len < needed) return 0;
    rtcp_header_encode(&bye->header, out);
    size_t pos = 4;
    for (size_t i = 0; i < bye->ssrc_count; i++) {
        put_u32_be(out + pos, bye->ssrcs[i]); pos += 4;
    }
    if (bye->reason) {
        size_t rlen = strlen(bye->reason);
        out[pos++] = (uint8_t)rlen;
        memcpy(out + pos, bye->reason, rlen); pos += rlen;
        size_t pad = (4 - ((1 + rlen) % 4)) % 4;
        memset(out + pos, 0, pad); pos += pad;
    }
    /* Header length: 32-bit words minus 1. */
    uint16_t length = (uint16_t)((pos / 4) - 1);
    out[2] = (uint8_t)(length >> 8);
    out[3] = (uint8_t)(length & 0xFF);
    return pos;
}

int rtcp_bye_decode(const uint8_t *in, size_t len, rtcp_bye_t *bye) {
    if (!in || !bye) return -1;
    memset(bye, 0, sizeof(*bye));
    if (rtcp_header_decode(in, len, &bye->header) != 0) return -1;
    if (bye->header.packet_type != RTCP_BYE) return -1;
    uint8_t rc = bye->header.v_p_rc & 0x1F;
    size_t needed = 4 + (size_t)rc * 4;
    if (len < needed) return -1;
    size_t pos = 4;
    bye->ssrc_count = rc;
    bye->ssrcs = (uint32_t *)calloc(rc ? rc : 1, sizeof(uint32_t));
    if (!bye->ssrcs) return -1;
    for (uint8_t i = 0; i < rc; i++) {
        bye->ssrcs[i] = get_u32_be(in + pos); pos += 4;
    }
    /* Optional reason string. */
    if (pos < len) {
        uint8_t rlen = in[pos++];
        if (pos + rlen <= len) {
            bye->reason = (char *)malloc(rlen + 1);
            if (bye->reason) {
                memcpy(bye->reason, in + pos, rlen);
                bye->reason[rlen] = '\0';
            }
        }
    }
    return 0;
}

void rtcp_bye_free(rtcp_bye_t *bye) {
    if (!bye) return;
    free(bye->ssrcs);
    free(bye->reason);
    free(bye);
}

void rtcp_sr_free(rtcp_sr_t *sr) {
    if (!sr) return;
    free(sr->reports);
    free(sr);
}

void rtcp_rr_free(rtcp_rr_t *rr) {
    if (!rr) return;
    free(rr->reports);
    free(rr);
}

void rtcp_sdes_free(rtcp_sdes_t *sdes) {
    if (!sdes) return;
    for (size_t c = 0; c < sdes->chunk_count; c++) {
        for (size_t i = 0; i < sdes->chunks[c].item_count; i++) {
            free(sdes->chunks[c].items[i].data);
        }
        free(sdes->chunks[c].items);
    }
    free(sdes->chunks);
    free(sdes);
}

uint64_t ntp_now(void) {
#if defined(_WIN32)
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER uli;
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    /* 100-nanosecond intervals since 1601-01-01 */
    uint64_t ns100 = uli.QuadPart;
    /* Convert to seconds since 1970, then to NTP (since 1900) */
    uint64_t secs_since_1970 = (ns100 / 10000000ULL) - 11644473600ULL;
    uint64_t secs_since_1900 = secs_since_1970 + 2208988800ULL;
    uint32_t frac = (uint32_t)((ns100 % 10000000ULL) * 0x100000000ULL / 10000000ULL);
    return ((uint64_t)secs_since_1900 << 32) | frac;
#else
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    uint64_t secs = (uint64_t)ts.tv_sec + 2208988800ULL;
    uint32_t frac = (uint32_t)((uint64_t)ts.tv_nsec * 0x100000000ULL / 1000000000ULL);
    return (secs << 32) | frac;
#endif
}

double ntp_to_seconds(uint64_t ntp) {
    uint64_t secs = ntp >> 32;
    uint32_t frac = (uint32_t)(ntp & 0xFFFFFFFFULL);
    return (double)secs + (double)frac / 4294967296.0;
}

double rtcp_interval(uint32_t members, uint32_t senders, int we_sent,
                     double avg_rtcp_size, double bandwidth) {
    const double MIN_RTCP_INTERVAL = 5.0;
    const double RTCP_BW_FRACTION = 0.05;
    double n = (double)members;
    double sender_fraction = (n > 0.0) ? (double)senders / n : 0.0;
    double rtcp_bw = bandwidth * RTCP_BW_FRACTION;
    double sender_bw = rtcp_bw * sender_fraction;
    double receiver_bw = rtcp_bw * (1.0 - sender_fraction);
    /* avg_rtcp_size is in bytes: convert to bits (* 8.0), not the reverse. */
    double avg_size_bits = avg_rtcp_size * 8.0;
    double t;
    if (we_sent) {
        t = (sender_bw > 0.0) ? avg_size_bits / sender_bw : MIN_RTCP_INTERVAL;
    } else {
        t = (receiver_bw > 0.0) ? avg_size_bits / receiver_bw : MIN_RTCP_INTERVAL;
    }
    /* Seed the RNG once. */
    static int seeded = 0;
    if (!seeded) {
        srand((unsigned int)(ntp_now() & 0xFFFFFFFFULL));
        seeded = 1;
    }
    /* Random variation [0.5, 1.5], clamped to the minimum interval. */
    double r = 0.5 + (double)rand() / (double)RAND_MAX;
    double result = t * r;
    return result > MIN_RTCP_INTERVAL ? result : MIN_RTCP_INTERVAL;
}
