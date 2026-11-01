#ifndef SP_DACP_H
#define SP_DACP_H
#include <stdbool.h>
// Send a DACP remote control command ("playpause", "nextitem", ...) to an AirPlay
// source in the background, like shairport-sync's dacp.c. One request at a time.
// Returns false when it could not be started.
bool dacp_send(const char *ip, unsigned port, const char *active_remote, const char *cmd);
#endif /* SP_DACP_H */
