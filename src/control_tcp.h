#ifndef CONTROL_TCP_H
#define CONTROL_TCP_H

#include <stdint.h>
#include <stddef.h>

#include "control.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Start a TCP control channel listening on the given port.
 * Accepts text commands: ROUTE_ADD, ROUTE_REMOVE, SUBSCRIBE, UNSUBSCRIBE, LIST, QUIT.
 * Runs until control_tcp_stop() is called. */
int control_tcp_start(control_t *c, uint16_t port);

/* Stop the TCP control channel and close the listening socket. */
void control_tcp_stop(void);

#ifdef __cplusplus
}
#endif

#endif /* CONTROL_TCP_H */
