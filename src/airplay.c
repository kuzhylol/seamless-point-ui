#include "airplay.h"

#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>

#define AIRPLAY_CONF "/etc/seamless-point/airplay.conf"
#define AIRPLAY_CTL "airplay-version-ctl"
#define AIRPLAY_DEFAULT "v2"

extern char **environ;

static pid_t child = -1;

static const char *env_or(const char *name, const char *def)
{
    const char *v = getenv(name);
    return (v && *v) ? v : def;
}

const char *airplay_get(void)
{
    // Same parsing as airplay-version-ctl: last valid AIRPLAY= line wins
    FILE *f = fopen(env_or("AIRPLAY_VERSION_CONF", AIRPLAY_CONF), "r");
    const char *v = AIRPLAY_DEFAULT;
    char line[64];

    if (!f)
        return v;
    while (fgets(line, sizeof(line), f)) {
        if (!strcmp(line, "AIRPLAY=v1\n") || !strcmp(line, "AIRPLAY=v1"))
            v = "v1";
        else if (!strcmp(line, "AIRPLAY=v2\n") || !strcmp(line, "AIRPLAY=v2"))
            v = "v2";
    }
    fclose(f);
    return v;
}

int airplay_set(const char *version)
{
    const char *ctl = env_or("AIRPLAY_VERSION_CTL", AIRPLAY_CTL);
    char *argv[] = { (char *)ctl, (char *)version, NULL };

    if (strcmp(version, "v1") && strcmp(version, "v2"))
        return -1;
    if (airplay_busy())
        return -1;
    if (posix_spawnp(&child, ctl, NULL, NULL, argv, environ) != 0) {
        child = -1;
        return -1;
    }
    return 0;
}

bool airplay_busy(void)
{
    if (child < 0)
        return false;
    if (waitpid(child, NULL, WNOHANG) == 0)
        return true;
    child = -1;
    return false;
}
