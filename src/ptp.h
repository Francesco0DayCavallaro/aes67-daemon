#ifndef PTP_H
#define PTP_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* PTPv2 message types (IEEE 1588) */
#define PTP_ANNOUNCE   0
#define PTP_SYNC       1
#define PTP_FOLLOW_UP  8
#define PTP_DELAY_REQ  5
#define PTP_DELAY_RESP 9

typedef struct {
    uint16_t sequence_id;
    uint8_t domain_number;
    int64_t offset_ns;       /* master offset from local clock */
    int64_t delay_ns;        /* mean path delay */
    int64_t last_sync_ts_ns; /* last Sync origin timestamp (local timebase) */
    int64_t last_followup_ts_ns; /* Follow-Up precise origin timestamp */
    int64_t last_delay_req_ts_ns;
    int64_t last_delay_resp_ts_ns;
    int synchronized;
} ptp_clock_t;

/* Initialize PTP ordinary clock (slave mode). interface_ip: local interface. */
ptp_clock_t *ptp_init(const char *interface_ip, uint8_t domain);

/* Shutdown PTP clock. */
void ptp_shutdown(ptp_clock_t *ptp);

/* Get current disciplined time in nanoseconds (local timebase). */
int64_t ptp_now_ns(const ptp_clock_t *ptp);

/* Handle incoming PTP event message (Sync/Follow-Up/Delay_Resp). */
void ptp_handle_event(ptp_clock_t *ptp, const uint8_t *data, size_t len);

/* Send a Sync message (master mode). */
int ptp_send_sync(ptp_clock_t *ptp, void *socket);

/* Send a Follow-Up (master mode, after Sync). Sent on the general port (320). */
int ptp_send_follow_up(ptp_clock_t *ptp, void *socket, uint16_t sequence_id,
                       int64_t precise_origin_ns);

/* Send a Delay_Req (slave mode). */
int ptp_send_delay_req(ptp_clock_t *ptp, void *socket);

/* Is the clock synchronized to a master? */
int ptp_is_synchronized(const ptp_clock_t *ptp);

/* Get current offset and delay from master (nanoseconds). */
int64_t ptp_get_offset_ns(const ptp_clock_t *ptp);
int64_t ptp_get_delay_ns(const ptp_clock_t *ptp);

/* Start PTP slave (join multicast, send Delay_Req, receive Sync/Follow-Up). */
int ptp_start_slave(ptp_clock_t *ptp, const char *interface_ip);

/* Stop PTP slave. */
void ptp_stop_slave(ptp_clock_t *ptp);

/* Set master mode (standalone clock source). */
void ptp_set_master(ptp_clock_t *ptp, int is_master);

#ifdef __cplusplus
}
#endif

#endif /* PTP_H */
