#ifndef CONTROL_H
#define CONTROL_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct control_t control_t;

/* Route entry: source device/channel -> destination device/channel */
typedef struct {
    char source_name[256];
    uint32_t source_channels;
    char dest_name[256];
    uint32_t dest_channels;
    int active;
} control_route_t;

/* Subscription state for a remote source */
typedef struct {
    char source_name[256];
    char multicast_group[16];
    uint16_t rtp_port;
    int subscribed;
} control_subscription_t;

control_t *control_init(const char *device_name, const char *domain_name);
void control_shutdown(control_t *c);

/* Add a route. Returns 0 on success, -1 if duplicate or invalid. */
int control_route_add(control_t *c, const char *source_name, uint32_t source_ch,
                      const char *dest_name, uint32_t dest_ch);

/* Remove a route. Returns 0 on success, -1 if not found. */
int control_route_remove(control_t *c, const char *source_name, const char *dest_name);

/* Subscribe to a remote source (join its RTP multicast group). */
int control_subscribe(control_t *c, const char *source_name,
                      const char *multicast_group, uint16_t rtp_port);

/* Unsubscribe from a source. */
int control_unsubscribe(control_t *c, const char *source_name);

/* Check if a route exists. */
int control_route_exists(control_t *c, const char *source_name, const char *dest_name);

/* Get route count. */
size_t control_route_count(const control_t *c);

/* Get route by index (for iteration). */
const control_route_t *control_route_at(const control_t *c, size_t index);

/* Get subscription count. */
size_t control_subscription_count(const control_t *c);

/* Get subscription by index (for iteration). Caller must hold the control
 * lock while using the returned pointer. */
const control_subscription_t *control_subscription_at(const control_t *c, size_t index);

/* Print routing table to log. */
void control_dump_routes(const control_t *c);

#ifdef __cplusplus
}
#endif

#endif /* CONTROL_H */
