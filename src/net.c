#include "net.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>

bool net_ipv4(const char *ifname, char *out, size_t n)
{
    struct ifaddrs *list, *ifa;
    const struct sockaddr_in *own = NULL, *other = NULL;

    out[0] = '\0';
    if (getifaddrs(&list) < 0)
        return false;
    for (ifa = list; ifa; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET)
            continue;
        if ((ifa->ifa_flags & IFF_LOOPBACK) || !(ifa->ifa_flags & IFF_UP))
            continue;
        if (!strcmp(ifa->ifa_name, ifname))
            own = (const struct sockaddr_in *)ifa->ifa_addr;
        else if (!other)
            other = (const struct sockaddr_in *)ifa->ifa_addr;
    }
    if (own || other)
        inet_ntop(AF_INET, &(own ? own : other)->sin_addr, out, (socklen_t)n);
    freeifaddrs(list);
    return out[0] != '\0';
}

bool net_link(const char *ifname)
{
    char path[64];
    char c = '0';
    FILE *f;

    snprintf(path, sizeof(path), "/sys/class/net/%s/carrier", ifname);
    f = fopen(path, "r");
    if (!f)
        return false;
    if (fread(&c, 1, 1, f) != 1)
        c = '0';
    fclose(f);
    return c == '1';
}
