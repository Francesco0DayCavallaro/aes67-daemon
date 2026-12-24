#include "config.h"
#include "log.h"
#include "cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

config_t config_defaults(void) {
    config_t c;
    memset(&c, 0, sizeof(c));

    /* Network defaults (AES67) */
    strcpy_s(c.network.multicast_group, sizeof(c.network.multicast_group), "239.69.1.1");
    c.network.rtp_port = 5004;
    c.network.rtcp_port = 5005;
    strcpy_s(c.network.interface_ip, sizeof(c.network.interface_ip), "0.0.0.0");
    c.network.ttl = 32;
    c.network.rx_buffer_size = 4 * 1024 * 1024;
    c.network.tx_buffer_size = 4 * 1024 * 1024;
    c.network.enable_rtcp = 1;

    /* Audio defaults (AES67: 48kHz, 24-bit, stereo, 1ms packets) */
    c.audio.sample_rate = 48000;
    c.audio.bit_depth = 24;
    c.audio.channels = 2;
    c.audio.samples_per_packet = 48;
    c.audio.ring_buffer_frames = 48000 * 2; /* 2 seconds */
    c.audio.target_latency_ms = 5;

    /* PTP defaults */
    c.ptp.enabled = 1;
    c.ptp.domain = 0;
    c.ptp.announce_interval = 1;
    c.ptp.sync_interval = 0;
    c.ptp.delay_req_interval = 0;
    c.ptp.priority1 = 128;
    c.ptp.priority2 = 128;
    strcpy_s(c.ptp.interface_ip, sizeof(c.ptp.interface_ip), "0.0.0.0");
    c.ptp.ptp_event_port = 319;
    c.ptp.ptp_general_port = 320;

    /* ASIO/WASAPI defaults */
    c.asio.use_asio = 0;
    c.asio.driver_name[0] = '\0';
    c.asio.wasapi_device_id[0] = '\0';
    c.asio.buffer_size = 256;
    c.asio.channel_map_count = 2;
    c.asio.channel_map[0] = 0;
    c.asio.channel_map[1] = 1;

    /* Logging defaults */
    strcpy_s(c.logging.level, sizeof(c.logging.level), "info");
    c.logging.file_path[0] = '\0';
    c.logging.max_file_size_mb = 10;
    c.logging.max_files = 5;

    /* Control (Dante-like) defaults */
    strcpy_s(c.control.device_name, sizeof(c.control.device_name), "aes67-device");
    strcpy_s(c.control.domain_name, sizeof(c.control.domain_name), "Default");
    c.control.offset_ms = -5; /* negative latency default */

    return c;
}

static void copy_string(char *dst, size_t dst_size, const char *src) {
    if (!src) { dst[0] = '\0'; return; }
    strncpy_s(dst, dst_size, src, _TRUNCATE);
}

config_t config_load(const char *path) {
    config_t c = config_defaults();

    if (!path || path[0] == '\0') {
        log_printf(LOG_WARN, "No config path specified, using defaults");
        return c;
    }

    FILE *f = fopen(path, "r");
    if (!f) {
        log_printf(LOG_WARN, "Config file not found: %s, using defaults", path);
        return c;
    }

    fseek(f, 0, SEEK_END);
    long file_size = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (file_size <= 0) {
        fclose(f);
        log_printf(LOG_WARN, "Config file empty: %s, using defaults", path);
        return c;
    }

    char *content = (char *)malloc(file_size + 1);
    if (!content) {
        fclose(f);
        log_printf(LOG_ERROR, "Failed to allocate memory for config file: %s", path);
        return c;
    }

    size_t read = fread(content, 1, file_size, f);
    content[read] = '\0';
    fclose(f);

    cJSON *root = cJSON_Parse(content);
    free(content);

    if (!root) {
        log_printf(LOG_WARN, "Failed to parse config JSON: %s, using defaults", path);
        return c;
    }

    /* Network */
    cJSON *net = cJSON_GetObjectItem(root, "network");
    if (net) {
        cJSON *item;
        item = cJSON_GetObjectItem(net, "multicast_group"); if (item && item->valuestring) copy_string(c.network.multicast_group, sizeof(c.network.multicast_group), item->valuestring);
        item = cJSON_GetObjectItem(net, "rtp_port"); if (item && item->type == cJSON_Number) c.network.rtp_port = (uint16_t)item->valueint;
        item = cJSON_GetObjectItem(net, "rtcp_port"); if (item && item->type == cJSON_Number) c.network.rtcp_port = (uint16_t)item->valueint;
        item = cJSON_GetObjectItem(net, "interface_ip"); if (item && item->valuestring) copy_string(c.network.interface_ip, sizeof(c.network.interface_ip), item->valuestring);
        item = cJSON_GetObjectItem(net, "ttl"); if (item && item->type == cJSON_Number) c.network.ttl = (uint8_t)item->valueint;
        item = cJSON_GetObjectItem(net, "rx_buffer_size"); if (item && item->type == cJSON_Number) c.network.rx_buffer_size = (size_t)item->valuedouble;
        item = cJSON_GetObjectItem(net, "tx_buffer_size"); if (item && item->type == cJSON_Number) c.network.tx_buffer_size = (size_t)item->valuedouble;
        item = cJSON_GetObjectItem(net, "enable_rtcp"); if (item) c.network.enable_rtcp = cJSON_GetBoolValue(item);
    }

    /* Audio */
    cJSON *aud = cJSON_GetObjectItem(root, "audio");
    if (aud) {
        cJSON *item;
        item = cJSON_GetObjectItem(aud, "sample_rate"); if (item && item->type == cJSON_Number) c.audio.sample_rate = (uint32_t)item->valueint;
        item = cJSON_GetObjectItem(aud, "bit_depth"); if (item && item->type == cJSON_Number) c.audio.bit_depth = (uint16_t)item->valueint;
        item = cJSON_GetObjectItem(aud, "channels"); if (item && item->type == cJSON_Number) c.audio.channels = (uint16_t)item->valueint;
        item = cJSON_GetObjectItem(aud, "samples_per_packet"); if (item && item->type == cJSON_Number) c.audio.samples_per_packet = (size_t)item->valuedouble;
        item = cJSON_GetObjectItem(aud, "ring_buffer_frames"); if (item && item->type == cJSON_Number) c.audio.ring_buffer_frames = (size_t)item->valuedouble;
        item = cJSON_GetObjectItem(aud, "target_latency_ms"); if (item && item->type == cJSON_Number) c.audio.target_latency_ms = (uint32_t)item->valueint;
    }

    /* PTP */
    cJSON *ptp = cJSON_GetObjectItem(root, "ptp");
    if (ptp) {
        cJSON *item;
        item = cJSON_GetObjectItem(ptp, "enabled"); if (item) c.ptp.enabled = cJSON_GetBoolValue(item);
        item = cJSON_GetObjectItem(ptp, "domain"); if (item && item->type == cJSON_Number) c.ptp.domain = (uint8_t)item->valueint;
        item = cJSON_GetObjectItem(ptp, "announce_interval"); if (item && item->type == cJSON_Number) c.ptp.announce_interval = (int8_t)item->valueint;
        item = cJSON_GetObjectItem(ptp, "sync_interval"); if (item && item->type == cJSON_Number) c.ptp.sync_interval = (int8_t)item->valueint;
        item = cJSON_GetObjectItem(ptp, "delay_req_interval"); if (item && item->type == cJSON_Number) c.ptp.delay_req_interval = (int8_t)item->valueint;
        item = cJSON_GetObjectItem(ptp, "priority1"); if (item && item->type == cJSON_Number) c.ptp.priority1 = (uint8_t)item->valueint;
        item = cJSON_GetObjectItem(ptp, "priority2"); if (item && item->type == cJSON_Number) c.ptp.priority2 = (uint8_t)item->valueint;
        item = cJSON_GetObjectItem(ptp, "interface_ip"); if (item && item->valuestring) copy_string(c.ptp.interface_ip, sizeof(c.ptp.interface_ip), item->valuestring);
        item = cJSON_GetObjectItem(ptp, "ptp_event_port"); if (item && item->type == cJSON_Number) c.ptp.ptp_event_port = (uint16_t)item->valueint;
        item = cJSON_GetObjectItem(ptp, "ptp_general_port"); if (item && item->type == cJSON_Number) c.ptp.ptp_general_port = (uint16_t)item->valueint;
    }

    /* ASIO */
    cJSON *asio = cJSON_GetObjectItem(root, "asio");
    if (asio) {
        cJSON *item;
        item = cJSON_GetObjectItem(asio, "use_asio"); if (item) c.asio.use_asio = cJSON_GetBoolValue(item);
        item = cJSON_GetObjectItem(asio, "driver_name"); if (item && item->valuestring) copy_string(c.asio.driver_name, sizeof(c.asio.driver_name), item->valuestring);
        item = cJSON_GetObjectItem(asio, "wasapi_device_id"); if (item && item->valuestring) copy_string(c.asio.wasapi_device_id, sizeof(c.asio.wasapi_device_id), item->valuestring);
        item = cJSON_GetObjectItem(asio, "buffer_size"); if (item && item->type == cJSON_Number) c.asio.buffer_size = (size_t)item->valuedouble;
        item = cJSON_GetObjectItem(asio, "channel_map");
        if (item && item->type == cJSON_Array) {
            size_t cmap_count = 0;
            cJSON *entry = item->child;
            while (entry && cmap_count < 16u) {
                if (entry->type == cJSON_Number)
                    c.asio.channel_map[cmap_count] = (uint32_t)entry->valueint;
                cmap_count++;
                entry = entry->next;
            }
            c.asio.channel_map_count = cmap_count;
        }
    }

    /* Logging */
    cJSON *log = cJSON_GetObjectItem(root, "logging");
    if (log) {
        cJSON *item;
        item = cJSON_GetObjectItem(log, "level"); if (item && item->valuestring) copy_string(c.logging.level, sizeof(c.logging.level), item->valuestring);
        item = cJSON_GetObjectItem(log, "file_path"); if (item && item->valuestring) copy_string(c.logging.file_path, sizeof(c.logging.file_path), item->valuestring);
        item = cJSON_GetObjectItem(log, "max_file_size_mb"); if (item && item->type == cJSON_Number) c.logging.max_file_size_mb = (uint64_t)item->valuedouble;
        item = cJSON_GetObjectItem(log, "max_files"); if (item && item->type == cJSON_Number) c.logging.max_files = (size_t)item->valuedouble;
    }

    /* Control */
    cJSON *ctrl = cJSON_GetObjectItem(root, "control");
    if (ctrl) {
        cJSON *item;
        item = cJSON_GetObjectItem(ctrl, "device_name"); if (item && item->valuestring) copy_string(c.control.device_name, sizeof(c.control.device_name), item->valuestring);
        item = cJSON_GetObjectItem(ctrl, "domain_name"); if (item && item->valuestring) copy_string(c.control.domain_name, sizeof(c.control.domain_name), item->valuestring);
        item = cJSON_GetObjectItem(ctrl, "offset_ms"); if (item && item->type == cJSON_Number) c.control.offset_ms = (int)item->valueint;
    }

    cJSON_Delete(root);
    return c;
}

int config_save(const config_t *cfg, const char *path) {
    if (!cfg || !path) return -1;

    cJSON *root = cJSON_CreateObject();

    cJSON *net = cJSON_CreateObject();
    cJSON_AddItemToObject(root, "network", net);
    cJSON_AddItemToObject(net, "multicast_group", cJSON_CreateString(cfg->network.multicast_group));
    cJSON_AddItemToObject(net, "rtp_port", cJSON_CreateNumber((double)cfg->network.rtp_port));
    cJSON_AddItemToObject(net, "rtcp_port", cJSON_CreateNumber((double)cfg->network.rtcp_port));
    cJSON_AddItemToObject(net, "interface_ip", cJSON_CreateString(cfg->network.interface_ip));
    cJSON_AddItemToObject(net, "ttl", cJSON_CreateNumber((double)cfg->network.ttl));
    cJSON_AddItemToObject(net, "rx_buffer_size", cJSON_CreateNumber((double)cfg->network.rx_buffer_size));
    cJSON_AddItemToObject(net, "tx_buffer_size", cJSON_CreateNumber((double)cfg->network.tx_buffer_size));
    cJSON_AddItemToObject(net, "enable_rtcp", cJSON_CreateBool(cfg->network.enable_rtcp));

    cJSON *aud = cJSON_CreateObject();
    cJSON_AddItemToObject(root, "audio", aud);
    cJSON_AddItemToObject(aud, "sample_rate", cJSON_CreateNumber((double)cfg->audio.sample_rate));
    cJSON_AddItemToObject(aud, "bit_depth", cJSON_CreateNumber((double)cfg->audio.bit_depth));
    cJSON_AddItemToObject(aud, "channels", cJSON_CreateNumber((double)cfg->audio.channels));
    cJSON_AddItemToObject(aud, "samples_per_packet", cJSON_CreateNumber((double)cfg->audio.samples_per_packet));
    cJSON_AddItemToObject(aud, "ring_buffer_frames", cJSON_CreateNumber((double)cfg->audio.ring_buffer_frames));
    cJSON_AddItemToObject(aud, "target_latency_ms", cJSON_CreateNumber((double)cfg->audio.target_latency_ms));

    cJSON *ptp = cJSON_CreateObject();
    cJSON_AddItemToObject(root, "ptp", ptp);
    cJSON_AddItemToObject(ptp, "enabled", cJSON_CreateBool(cfg->ptp.enabled));
    cJSON_AddItemToObject(ptp, "domain", cJSON_CreateNumber((double)cfg->ptp.domain));
    cJSON_AddItemToObject(ptp, "announce_interval", cJSON_CreateNumber((double)cfg->ptp.announce_interval));
    cJSON_AddItemToObject(ptp, "sync_interval", cJSON_CreateNumber((double)cfg->ptp.sync_interval));
    cJSON_AddItemToObject(ptp, "delay_req_interval", cJSON_CreateNumber((double)cfg->ptp.delay_req_interval));
    cJSON_AddItemToObject(ptp, "priority1", cJSON_CreateNumber((double)cfg->ptp.priority1));
    cJSON_AddItemToObject(ptp, "priority2", cJSON_CreateNumber((double)cfg->ptp.priority2));
    cJSON_AddItemToObject(ptp, "interface_ip", cJSON_CreateString(cfg->ptp.interface_ip));
    cJSON_AddItemToObject(ptp, "ptp_event_port", cJSON_CreateNumber((double)cfg->ptp.ptp_event_port));
    cJSON_AddItemToObject(ptp, "ptp_general_port", cJSON_CreateNumber((double)cfg->ptp.ptp_general_port));

    cJSON *asio = cJSON_CreateObject();
    cJSON_AddItemToObject(root, "asio", asio);
    cJSON_AddItemToObject(asio, "use_asio", cJSON_CreateBool(cfg->asio.use_asio));
    cJSON_AddItemToObject(asio, "driver_name", cJSON_CreateString(cfg->asio.driver_name));
    cJSON_AddItemToObject(asio, "wasapi_device_id", cJSON_CreateString(cfg->asio.wasapi_device_id));
    cJSON_AddItemToObject(asio, "buffer_size", cJSON_CreateNumber((double)cfg->asio.buffer_size));
    cJSON *cmap = cJSON_CreateArray();
    for (size_t i = 0; i < cfg->asio.channel_map_count && i < 16u; i++)
        cJSON_AddItemToArray(cmap, cJSON_CreateNumber((double)cfg->asio.channel_map[i]));
    cJSON_AddItemToObject(asio, "channel_map", cmap);

    cJSON *logobj = cJSON_CreateObject();
    cJSON_AddItemToObject(root, "logging", logobj);
    cJSON_AddItemToObject(logobj, "level", cJSON_CreateString(cfg->logging.level));
    cJSON_AddItemToObject(logobj, "file_path", cJSON_CreateString(cfg->logging.file_path));
    cJSON_AddItemToObject(logobj, "max_file_size_mb", cJSON_CreateNumber((double)cfg->logging.max_file_size_mb));
    cJSON_AddItemToObject(logobj, "max_files", cJSON_CreateNumber((double)cfg->logging.max_files));

    cJSON *ctrl = cJSON_CreateObject();
    cJSON_AddItemToObject(root, "control", ctrl);
    cJSON_AddItemToObject(ctrl, "device_name", cJSON_CreateString(cfg->control.device_name));
    cJSON_AddItemToObject(ctrl, "domain_name", cJSON_CreateString(cfg->control.domain_name));
    cJSON_AddItemToObject(ctrl, "offset_ms", cJSON_CreateNumber((double)cfg->control.offset_ms));

    char *json = cJSON_Print(root);
    cJSON_Delete(root);

    if (!json) return -1;

    FILE *f = fopen(path, "w");
    if (!f) { free(json); return -1; }
    fputs(json, f);
    fclose(f);
    free(json);
    return 0;
}

int config_validate(const config_t *cfg, char *err, size_t err_len) {
    if (!cfg) {
        if (err && err_len > 0) strncpy_s(err, err_len, "config is null", _TRUNCATE);
        return -1;
    }

    if (cfg->audio.sample_rate != 48000) {
        if (err && err_len > 0) strncpy_s(err, err_len, "Only 48000 Hz sample rate supported", _TRUNCATE);
        return -1;
    }
    if (cfg->audio.bit_depth != 24) {
        if (err && err_len > 0) strncpy_s(err, err_len, "Only 24-bit depth supported", _TRUNCATE);
        return -1;
    }
    if (cfg->audio.channels < 1 || cfg->audio.channels > 8) {
        if (err && err_len > 0) strncpy_s(err, err_len, "Channels must be between 1 and 8", _TRUNCATE);
        return -1;
    }
    if (cfg->audio.samples_per_packet == 0) {
        if (err && err_len > 0) strncpy_s(err, err_len, "samples_per_packet must be > 0", _TRUNCATE);
        return -1;
    }
    if (cfg->network.rtp_port == 0) {
        if (err && err_len > 0) strncpy_s(err, err_len, "Invalid RTP port", _TRUNCATE);
        return -1;
    }
    if (cfg->network.rtcp_port == 0) {
        if (err && err_len > 0) strncpy_s(err, err_len, "Invalid RTCP port", _TRUNCATE);
        return -1;
    }
    if (cfg->control.offset_ms < -1000 || cfg->control.offset_ms > 1000) {
        if (err && err_len > 0) strncpy_s(err, err_len, "offset_ms must be between -1000 and 1000", _TRUNCATE);
        return -1;
    }
    return 0;
}
