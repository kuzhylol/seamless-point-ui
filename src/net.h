#ifndef SP_NET_H
#define SP_NET_H

#include <stdbool.h>
#include <stddef.h>

#define NET_IFNAME "eth0"

// IPv4 address of ifname, else of the first other non-loopback interface
bool net_ipv4(const char *ifname, char *out, size_t n);
// True when ifname has a link: a cable plugged in and a peer on its other end
bool net_link(const char *ifname);

#endif /* SP_NET_H */
