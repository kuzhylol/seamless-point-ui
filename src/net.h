#ifndef SP_NET_H
#define SP_NET_H

#include <stdbool.h>
#include <stddef.h>

// IPv4 address of ifname, else of the first other non-loopback interface
bool net_ipv4(const char *ifname, char *out, size_t n);

#endif /* SP_NET_H */
