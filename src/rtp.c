#include "rtp.h"

#include <stdlib.h>
#include <string.h>

rtp_header_t rtp_header_create(uint8_t payload_type, int marker,
                               uint16_t sequence, uint32_t timestamp, uint32_t ssrc) {
    rtp_header_t h;
    memset(&h, 0, sizeof(h));
    h.v_px_cc = (RTP_VERSION << 6); /* V=2, P=0, X=0, CC=0 */
    h.m_pt = payload_type & 0x7F;
    if (marker) h.m_pt |= 0x80;
    h.sequence = sequence;
    h.timestamp = timestamp;
    h.ssrc = ssrc;
    return h;
}

void rtp_header_encode(const rtp_header_t *h, uint8_t *out) {
    out[0] = h->v_px_cc;
    out[1] = h->m_pt;
    out[2] = (uint8_t)(h->sequence >> 8);
    out[3] = (uint8_t)(h->sequence & 0xFF);
    out[4] = (uint8_t)(h->timestamp >> 24);
    out[5] = (uint8_t)((h->timestamp >> 16) & 0xFF);
    out[6] = (uint8_t)((h->timestamp >> 8) & 0xFF);
    out[7] = (uint8_t)(h->timestamp & 0xFF);
    out[8] = (uint8_t)(h->ssrc >> 24);
    out[9] = (uint8_t)((h->ssrc >> 16) & 0xFF);
    out[10] = (uint8_t)((h->ssrc >> 8) & 0xFF);
    out[11] = (uint8_t)(h->ssrc & 0xFF);
}

int rtp_header_decode(const uint8_t *in, size_t len, rtp_header_t *h) {
    if (len < RTP_HEADER_SIZE) return -1;
    memset(h, 0, sizeof(*h));
    h->v_px_cc = in[0];
    h->m_pt = in[1];
    h->sequence = (uint16_t)((in[2] << 8) | in[3]);
    h->timestamp = ((uint32_t)in[4] << 24) | ((uint32_t)in[5] << 16) |
                   ((uint32_t)in[6] << 8) | (uint32_t)in[7];
    h->ssrc = ((uint32_t)in[8] << 24) | ((uint32_t)in[9] << 16) |
              ((uint32_t)in[10] << 8) | (uint32_t)in[11];
    if ((h->v_px_cc >> 6) != RTP_VERSION) return -1;
    return 0;
}

size_t rtp_packet_encode(const rtp_packet_t *pkt, uint8_t *out, size_t out_len) {
    size_t needed = RTP_HEADER_SIZE + pkt->payload_len;
    if (out_len < needed) return 0;
    rtp_header_encode(&pkt->header, out);
    memcpy(out + RTP_HEADER_SIZE, pkt->payload, pkt->payload_len);
    return needed;
}

int rtp_packet_decode(const uint8_t *in, size_t len, rtp_packet_t *pkt) {
    if (len < RTP_HEADER_SIZE) return -1;
    memset(pkt, 0, sizeof(*pkt));
    if (rtp_header_decode(in, len, &pkt->header) != 0) return -1;
    pkt->payload_len = len - RTP_HEADER_SIZE;
    pkt->payload = 0;
    if (pkt->payload_len > 0) {
        pkt->payload = (uint8_t *)malloc(pkt->payload_len);
        if (!pkt->payload) return -1;
        memcpy(pkt->payload, in + RTP_HEADER_SIZE, pkt->payload_len);
    }
    return 0;
}

void rtp_packet_free(rtp_packet_t *pkt) {
    if (!pkt) return;
    free(pkt->payload);
    pkt->payload = 0;
    pkt->payload_len = 0;
}

size_t rtp_payload_from_samples(const int32_t *samples, size_t frame_count,
                                uint8_t *out, size_t out_len) {
    size_t needed = frame_count * 3; /* 3 bytes per 24-bit sample */
    if (out_len < needed) return 0;
    size_t pos = 0;
    for (size_t i = 0; i < frame_count; i++) {
        int32_t s = samples[i];
        /* Clamp to 24-bit signed range */
        if (s > 0x7FFFFF) s = 0x7FFFFF;
        if (s < -0x800000) s = -0x800000;
        uint32_t u = (uint32_t)(s & 0xFFFFFF);
        out[pos++] = (uint8_t)((u >> 16) & 0xFF);
        out[pos++] = (uint8_t)((u >> 8) & 0xFF);
        out[pos++] = (uint8_t)(u & 0xFF);
    }
    return needed;
}

size_t rtp_samples_from_payload(const uint8_t *payload, size_t payload_len,
                                int32_t *out, size_t out_samples) {
    if (!payload || !out) return 0;
    size_t frame_count = payload_len / 3;
    if (frame_count > out_samples) frame_count = out_samples;
    for (size_t i = 0; i < frame_count; i++) {
        uint32_t u = ((uint32_t)payload[i * 3] << 16) |
                     ((uint32_t)payload[i * 3 + 1] << 8) |
                     (uint32_t)payload[i * 3 + 2];
        /* Sign-extend 24-bit to 32-bit */
        int32_t s = (int32_t)(u << 8) >> 8;
        out[i] = s;
    }
    return frame_count;
}
