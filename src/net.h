#ifndef NET_H
#define NET_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#endif

typedef struct net_socket_t net_socket_t;

/* Create a UDP socket bound to port, optionally joining a multicast group.
 * interface_ip: local interface IP ("0.0.0.0" for any). group: multicast group or NULL.
 * ttl: multicast TTL. rx_buffer/tx_buffer: socket buffer sizes in bytes. */
net_socket_t *net_udp_create(const char *interface_ip, uint16_t port,
                             const char *group, uint8_t ttl,
                             size_t rx_buffer, size_t tx_buffer);

/* Send to destination address. Returns bytes sent or -1 on error. */
int net_send(net_socket_t *sock, const void *data, size_t len,
             const void *dest_addr, size_t dest_addr_len);

/* Receive from socket (blocking with timeout_ms). Returns bytes received or -1. */
int net_recv(net_socket_t *sock, void *buf, size_t len,
             void *src_addr, size_t *src_addr_len, int timeout_ms);

/* Close socket. */
void net_close(net_socket_t *sock);

/* Initialize Winsock (Windows). Call once at startup. Returns 0 on success. */
int net_init(void);

/* Cleanup Winsock (Windows). Call once at shutdown. */
void net_cleanup(void);

/* Convert IP string to sockaddr_in. Returns 0 on success. */
int net_addr_from_string(const char *ip_str, uint16_t port, void *addr, size_t *addr_len);

#ifdef __cplusplus
}
#endif

#endif /* NET_H */
