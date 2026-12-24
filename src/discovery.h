#ifndef DISCOVERY_H
#define DISCOVERY_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct discovery_t discovery_t;

/* Callback for discovered peers: name, domain, SDP session description. */
typedef void (*discovery_peer_cb)(const char *name, const char *domain,
                                  const char *sdp, void *user_data);

/* Initialize mDNS-SD discovery. instance_name: our Dante-like device name.
 * rtp_port: our RTP port. control_port: our TCP control port. */
discovery_t *discovery_init(const char *instance_name, const char *domain,
                            uint16_t rtp_port, uint16_t control_port);

/* Shutdown discovery. */
void discovery_shutdown(discovery_t *d);

/* Announce our presence on the multicast DNS channel. */
int discovery_announce(discovery_t *d);

/* Browse for peers. Calls cb for each discovered peer. Runs until stop flag set. */
int discovery_browse(discovery_t *d, discovery_peer_cb cb, void *user_data);

/* Generate an SDP session description for our stream. */
char *discovery_generate_sdp(uint16_t rtp_port, const char *multicast_group);

/* Parse an incoming SDP and extract multicast group + RTP port.
 * Returns 0 on success. */
int discovery_parse_sdp(const char *sdp, char *group_out, size_t group_len,
                        uint16_t *port_out);

#ifdef __cplusplus
}
#endif

#endif /* DISCOVERY_H */
