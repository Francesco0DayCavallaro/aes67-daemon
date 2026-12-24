#ifndef RTP_H
#define RTP_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RTP_VERSION 2
#define RTP_PAYLOAD_TYPE_L24_48K_STEREO 98u
#define RTP_HEADER_SIZE 12
#define MAX_RTP_PACKET_SIZE 1472

typedef struct {
    uint8_t v_px_cc;   /* V(2) | P(1) | X(1) | CC(4) */
    uint8_t m_pt;      /* M(1) | PT(7) */
    uint16_t sequence;
    uint32_t timestamp;
    uint32_t ssrc;
} rtp_header_t;

typedef struct {
    rtp_header_t header;
    uint8_t *payload;
    size_t payload_len;
} rtp_packet_t;

/* Create header. marker=1 sets the marker bit. */
rtp_header_t rtp_header_create(uint8_t payload_type, int marker,
                               uint16_t sequence, uint32_t timestamp, uint32_t ssrc);

/* Encode header to 12 bytes (network byte order). */
void rtp_header_encode(const rtp_header_t *h, uint8_t *out);

/* Decode 12 bytes into header. Returns 0 on success, -1 on error. */
int rtp_header_decode(const uint8_t *in, size_t len, rtp_header_t *h);

/* Accessors */
static inline int rtp_marker(const rtp_header_t *h) { return (h->m_pt & 0x80) != 0; }
static inline uint8_t rtp_payload_type(const rtp_header_t *h) { return h->m_pt & 0x7F; }

/* Packet encode/decode */
size_t rtp_packet_encode(const rtp_packet_t *pkt, uint8_t *out, size_t out_len);
int rtp_packet_decode(const uint8_t *in, size_t len, rtp_packet_t *pkt);

/* Free payload allocated by rtp_packet_decode. */
void rtp_packet_free(rtp_packet_t *pkt);

/* Convert interleaved i32 samples to 24-bit big-endian payload (AES67 L24) */
size_t rtp_payload_from_samples(const int32_t *samples, size_t frame_count,
                                uint8_t *out, size_t out_len);

/* Convert 24-bit big-endian payload back to interleaved i32 samples */
size_t rtp_samples_from_payload(const uint8_t *payload, size_t payload_len,
                                int32_t *out, size_t out_samples);

#ifdef __cplusplus
}
#endif

#endif /* RTP_H */
