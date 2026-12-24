#include "control.h"
#include "log.h"

#if defined(_WIN32)
#include <windows.h>
#endif

#include <stdlib.h>
#include <string.h>

#define MAX_ROUTES 64
#define MAX_SUBSCRIPTIONS 64

#if defined(_WIN32)
#define CTL_LOCK(c) EnterCriticalSection(&(c)->lock)
#define CTL_UNLOCK(c) LeaveCriticalSection(&(c)->lock)
#else
#define CTL_LOCK(c) ((void)0)
#define CTL_UNLOCK(c) ((void)0)
#endif

struct control_t {
    char device_name[256];
    char domain_name[256];
#if defined(_WIN32)
    CRITICAL_SECTION lock; /* serializes access to routes and subscriptions */
#endif
    control_route_t routes[MAX_ROUTES];
    size_t route_count;
    control_subscription_t subscriptions[MAX_SUBSCRIPTIONS];
    size_t subscription_count;
};

control_t *control_init(const char *device_name, const char *domain_name) {
    control_t *c = (control_t *)calloc(1, sizeof(control_t));
    if (!c) return 0;
    strncpy_s(c->device_name, sizeof(c->device_name),
              device_name ? device_name : "aes67-device", _TRUNCATE);
    strncpy_s(c->domain_name, sizeof(c->domain_name),
              domain_name ? domain_name : "Default", _TRUNCATE);
    c->route_count = 0;
    c->subscription_count = 0;
#if defined(_WIN32)
    InitializeCriticalSection(&c->lock);
#endif
    log_printf(LOG_INFO, "Control plane initialized: device=%s, domain=%s",
               c->device_name, c->domain_name);
    return c;
}

void control_shutdown(control_t *c) {
    if (!c) return;
#if defined(_WIN32)
    DeleteCriticalSection(&c->lock);
#endif
    free(c);
}

int control_route_add(control_t *c, const char *source_name, uint32_t source_ch,
                      const char *dest_name, uint32_t dest_ch) {
    if (!c || !source_name || !dest_name) return -1;
    CTL_LOCK(c);
    if (c->route_count >= MAX_ROUTES) {
        CTL_UNLOCK(c);
        return -1;
    }

    /* Check duplicate */
    for (size_t i = 0; i < c->route_count; i++) {
        if (strcmp(c->routes[i].source_name, source_name) == 0 &&
            strcmp(c->routes[i].dest_name, dest_name) == 0) {
            CTL_UNLOCK(c);
            log_printf(LOG_WARN, "Route already exists: %s -> %s", source_name, dest_name);
            return -1;
        }
    }

    control_route_t *r = &c->routes[c->route_count];
    strncpy_s(r->source_name, sizeof(r->source_name), source_name, _TRUNCATE);
    strncpy_s(r->dest_name, sizeof(r->dest_name), dest_name, _TRUNCATE);
    r->source_channels = source_ch;
    r->dest_channels = dest_ch;
    r->active = 1;
    c->route_count++;
    CTL_UNLOCK(c);

    log_printf(LOG_INFO, "Route added: %s (%u ch) -> %s (%u ch)",
               source_name, source_ch, dest_name, dest_ch);
    return 0;
}

int control_route_remove(control_t *c, const char *source_name, const char *dest_name) {
    if (!c || !source_name || !dest_name) return -1;
    CTL_LOCK(c);
    for (size_t i = 0; i < c->route_count; i++) {
        if (strcmp(c->routes[i].source_name, source_name) == 0 &&
            strcmp(c->routes[i].dest_name, dest_name) == 0) {
            /* Move last element into this slot */
            c->routes[i] = c->routes[c->route_count - 1];
            c->route_count--;
            CTL_UNLOCK(c);
            log_printf(LOG_INFO, "Route removed: %s -> %s", source_name, dest_name);
            return 0;
        }
    }
    CTL_UNLOCK(c);
    log_printf(LOG_WARN, "Route not found: %s -> %s", source_name, dest_name);
    return -1;
}

int control_subscribe(control_t *c, const char *source_name,
                      const char *multicast_group, uint16_t rtp_port) {
    if (!c || !source_name || !multicast_group) return -1;
    CTL_LOCK(c);
    if (c->subscription_count >= MAX_SUBSCRIPTIONS) {
        CTL_UNLOCK(c);
        return -1;
    }

    /* Check duplicate */
    for (size_t i = 0; i < c->subscription_count; i++) {
        if (strcmp(c->subscriptions[i].source_name, source_name) == 0) {
            CTL_UNLOCK(c);
            log_printf(LOG_WARN, "Already subscribed to %s", source_name);
            return -1;
        }
    }

    control_subscription_t *s = &c->subscriptions[c->subscription_count];
    strncpy_s(s->source_name, sizeof(s->source_name), source_name, _TRUNCATE);
    strncpy_s(s->multicast_group, sizeof(s->multicast_group), multicast_group, _TRUNCATE);
    s->rtp_port = rtp_port;
    s->subscribed = 1;
    c->subscription_count++;
    CTL_UNLOCK(c);

    log_printf(LOG_INFO, "Subscribed to %s at %s:%u",
               source_name, multicast_group, rtp_port);
    return 0;
}

int control_unsubscribe(control_t *c, const char *source_name) {
    if (!c || !source_name) return -1;
    CTL_LOCK(c);
    for (size_t i = 0; i < c->subscription_count; i++) {
        if (strcmp(c->subscriptions[i].source_name, source_name) == 0) {
            c->subscriptions[i] = c->subscriptions[c->subscription_count - 1];
            c->subscription_count--;
            CTL_UNLOCK(c);
            log_printf(LOG_INFO, "Unsubscribed from %s", source_name);
            return 0;
        }
    }
    CTL_UNLOCK(c);
    return -1;
}

int control_route_exists(control_t *c, const char *source_name, const char *dest_name) {
    if (!c || !source_name || !dest_name) return 0;
    CTL_LOCK((control_t *)c);
    int found = 0;
    for (size_t i = 0; i < c->route_count; i++) {
        if (strcmp(c->routes[i].source_name, source_name) == 0 &&
            strcmp(c->routes[i].dest_name, dest_name) == 0) {
            found = 1;
            break;
        }
    }
    CTL_UNLOCK((control_t *)c);
    return found;
}

size_t control_route_count(const control_t *c) {
    if (!c) return 0;
    CTL_LOCK((control_t *)c);
    size_t n = c->route_count;
    CTL_UNLOCK((control_t *)c);
    return n;
}

const control_route_t *control_route_at(const control_t *c, size_t index) {
    if (!c) return 0;
    CTL_LOCK((control_t *)c);
    if (index >= c->route_count) {
        CTL_UNLOCK((control_t *)c);
        return 0;
    }
    /* Returned pointer is transient: the caller must hold c->lock (via the
     * surrounding iteration) while using it, since a concurrent remove may
     * move the last route into this slot. */
    return &c->routes[index];
}

size_t control_subscription_count(const control_t *c) {
    if (!c) return 0;
    CTL_LOCK((control_t *)c);
    size_t n = c->subscription_count;
    CTL_UNLOCK((control_t *)c);
    return n;
}

const control_subscription_t *control_subscription_at(const control_t *c, size_t index) {
    if (!c) return 0;
    CTL_LOCK((control_t *)c);
    if (index >= c->subscription_count) {
        CTL_UNLOCK((control_t *)c);
        return 0;
    }
    /* See control_route_at: the returned pointer is transient. */
    return &c->subscriptions[index];
}

void control_dump_routes(const control_t *c) {
    if (!c) return;
    CTL_LOCK((control_t *)c);
    log_printf(LOG_INFO, "=== Routing Table (%zu routes) ===", c->route_count);
    for (size_t i = 0; i < c->route_count; i++) {
        const control_route_t *r = &c->routes[i];
        log_printf(LOG_INFO, "  %s (%u ch) -> %s (%u ch) [%s]",
                   r->source_name, r->source_channels,
                   r->dest_name, r->dest_channels,
                   r->active ? "active" : "inactive");
    }
    log_printf(LOG_INFO, "=== Subscriptions (%zu) ===", c->subscription_count);
    for (size_t i = 0; i < c->subscription_count; i++) {
        const control_subscription_t *s = &c->subscriptions[i];
        log_printf(LOG_INFO, "  %s at %s:%u [%s]",
                   s->source_name, s->multicast_group, s->rtp_port,
                   s->subscribed ? "subscribed" : "unsubscribed");
    }
    CTL_UNLOCK((control_t *)c);
}
