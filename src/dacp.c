#include "dacp.h"

#include <netdb.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

// Link-local IPv6 sources need a scope
#define DACP_IFNAME "eth0"
#define DACP_TIMEOUT_MS 1000

struct dacp_req {
    char host[80];
    char port[8];
    char request[256];
};

static int busy;

static void set_timeouts(int fd)
{
    struct timeval tv = { .tv_sec = DACP_TIMEOUT_MS / 1000, .tv_usec = DACP_TIMEOUT_MS % 1000 * 1000 };

    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
}

static void *dacp_thread(void *arg)
{
    struct dacp_req *r = arg;
    struct addrinfo hints = { .ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM };
    struct addrinfo *res = NULL;
    char reply[256];
    int fd = -1;

    if (getaddrinfo(r->host, r->port, &hints, &res) == 0 && res) {
        fd = socket(res->ai_family, res->ai_socktype | SOCK_CLOEXEC, res->ai_protocol);
        if (fd >= 0) {
            // SO_SNDTIMEO also bounds connect() on Linux
            set_timeouts(fd);
            if (connect(fd, res->ai_addr, res->ai_addrlen) == 0 &&
                send(fd, r->request, strlen(r->request), MSG_NOSIGNAL) > 0)
                (void)recv(fd, reply, sizeof(reply), 0); // the source answers 204 No Content
            close(fd);
        }
        freeaddrinfo(res);
    }
    free(r);
    __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
    return NULL;
}

// Header values come from the network: refuse anything that could break the request
static bool token_ok(const char *s, size_t max)
{
    size_t n = strlen(s);

    if (n == 0 || n >= max)
        return false;
    for (size_t i = 0; i < n; i++)
        if (s[i] <= ' ' || s[i] == 0x7f)
            return false;
    return true;
}

bool dacp_send(const char *ip, unsigned port, const char *active_remote, const char *cmd)
{
    struct dacp_req *r;
    pthread_attr_t attr;
    pthread_t th;
    bool ok;

    if (!port || port > 65535 || !token_ok(ip, 64) || !token_ok(active_remote, 32) || !token_ok(cmd, 32))
        return false;
    if (__atomic_exchange_n(&busy, 1, __ATOMIC_ACQ_REL))
        return false;
    r = calloc(1, sizeof(*r));
    if (!r) {
        __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
        return false;
    }
    if (!strncmp(ip, "fe80", 4) && !strchr(ip, '%'))
        snprintf(r->host, sizeof(r->host), "%s%%%s", ip, DACP_IFNAME);
    else
        snprintf(r->host, sizeof(r->host), "%s", ip);
    snprintf(r->port, sizeof(r->port), "%u", port);
    snprintf(r->request, sizeof(r->request),
             "GET /ctrl-int/1/%s HTTP/1.1\r\nHost: %s:%u\r\nActive-Remote: %s\r\n\r\n", cmd, ip, port,
             active_remote);
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    ok = pthread_create(&th, &attr, dacp_thread, r) == 0;
    pthread_attr_destroy(&attr);
    if (!ok) {
        free(r);
        __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
    }
    return ok;
}
