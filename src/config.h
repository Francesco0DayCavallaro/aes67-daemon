#ifndef CONFIG_H
#define CONFIG_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char multicast_group[16];   /* e.g. "239.69.1.1" */
    uint16_t rtp_port;          /* default 5004 */
    uint16_t rtcp_port;         /* default 5005 */
    char interface_ip[16];      /* local interface to bind */
    uint8_t ttl;                /* default 32 */
    size_t rx_buffer_size;      /* bytes */
    size_t tx_buffer_size;      /* bytes */
    int enable_rtcp;            /* 0/1 */
} config_network_t;

typedef struct {
    uint32_t sample_rate;       /* default 48000 */
    uint16_t bit_depth;         /* default 24 */
    uint16_t channels;          /* default 2 */
    size_t samples_per_packet;  /* default 48 (1 ms @ 48kHz) */
    size_t ring_buffer_frames;  /* default 96000 (2 seconds) */
    uint32_t target_latency_ms; /* default 5 */
} config_audio_t;

typedef struct {
    int enabled;                /* default 1 */
    uint8_t domain;             /* default 0 */
    int8_t announce_interval;   /* default 1 (2s) */
    int8_t sync_interval;       /* default 0 (1s) */
    int8_t delay_req_interval;  /* default 0 (1s) */
    uint8_t priority1;          /* default 128 */
    uint8_t priority2;          /* default 128 */
    char interface_ip[16];      /* PTP interface IP */
    uint16_t ptp_event_port;    /* default 319 */
    uint16_t ptp_general_port;  /* default 320 */
} config_ptp_t;

typedef struct {
    int use_asio;               /* default 0 */
    char driver_name[256];      /* ASIO driver name if use_asio */
    char wasapi_device_id[256]; /* WASAPI device ID */
    size_t buffer_size;         /* frames, default 256 */
    uint32_t channel_map[16];   /* ASIO channel -> AES67 channel mapping */
    size_t channel_map_count;
} config_asio_t;

typedef struct {
    char level[16];             /* default "info" */
    char file_path[260];        /* optional log file path */
    uint64_t max_file_size_mb;  /* default 10 */
    size_t max_files;           /* default 5 */
} config_logging_t;

typedef struct {
    char device_name[256];      /* Dante-like device name */
    char domain_name[256];      /* Dante-like domain name */
    int offset_ms;              /* negative latency offset, default -5 */
} config_control_t;

typedef struct {
    config_network_t network;
    config_audio_t audio;
    config_ptp_t ptp;
    config_asio_t asio;
    config_logging_t logging;
    config_control_t control;
} config_t;

/* Load config from JSON file. Returns defaults if file missing or invalid. */
config_t config_load(const char *path);

/* Save config to JSON file. Returns 0 on success, non-zero on error. */
int config_save(const config_t *cfg, const char *path);

/* Validate config values. Returns 0 if valid, non-zero with message in err. */
int config_validate(const config_t *cfg, char *err, size_t err_len);

/* Return a config_t with all defaults filled in. */
config_t config_defaults(void);

#ifdef __cplusplus
}
#endif

#endif /* CONFIG_H */
