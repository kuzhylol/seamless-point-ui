#define _GNU_SOURCE
#include "pin.h"

#include <fcntl.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define PIN_CONF "/etc/seamless-point/airplay-password.conf"
#define PIN_CTL "airplay-password-ctl"

extern char **environ;

static pid_t child = -1;

static const char *env_or(const char *name, const char *def)
{
    const char *v = getenv(name);
    return (v && *v) ? v : def;
}

static bool valid_dev(const char *dev)
{
    if (!dev || !*dev)
        return false;
    for (const char *c = dev; *c; c++)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9')))
            return false;
    return true;
}

// Last "DEV=password" line wins, as for airplay-password-ctl
bool pin_get(const char *dev, char *out, size_t size)
{
    FILE *f;
    char line[160];
    size_t n = strlen(dev);
    bool found = false;

    out[0] = '\0';
    if (!valid_dev(dev) || !(f = fopen(env_or("SP_PIN_CONF", PIN_CONF), "r")))
        return false;
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strncmp(line, dev, n) || line[n] != '=')
            continue;
        snprintf(out, size, "%s", line + n + 1);
        found = out[0] != '\0';
    }
    fclose(f);
    if (!found)
        out[0] = '\0';
    return found;
}

bool pin_busy(void)
{
    if (child >= 0 && waitpid(child, NULL, WNOHANG) != 0)
        child = -1;
    return child >= 0;
}

// airplay-password-ctl CMD DEV [-], with input on its stdin when given
static int run(const char *cmd, const char *dev, const char *input)
{
    const char *ctl = env_or("SP_PIN_CTL", PIN_CTL);
    char *argv[] = { (char *)ctl, (char *)cmd, (char *)dev, input ? "-" : NULL, NULL };
    posix_spawn_file_actions_t fa;
    int fds[2] = { -1, -1 }, rc;

    if (!valid_dev(dev) || pin_busy())
        return -1;
    if (input && pipe2(fds, O_CLOEXEC) < 0)
        return -1;
    posix_spawn_file_actions_init(&fa);
    if (input)
        posix_spawn_file_actions_adddup2(&fa, fds[0], 0);
    rc = posix_spawnp(&child, ctl, &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    if (input) {
        close(fds[0]);
        if (rc == 0 && (write(fds[1], input, strlen(input)) < 0 || write(fds[1], "\n", 1) < 0))
            fprintf(stderr, "seamless-point-ui: %s: cannot hand the code to %s\n", dev, ctl);
        close(fds[1]);
    }
    if (rc != 0) {
        child = -1;
        fprintf(stderr, "seamless-point-ui: %s: cannot start %s\n", dev, ctl);
        return -1;
    }
    return 0;
}

// Bytes from 250 up are dropped, so every digit is as likely
int pin_new(const char *dev, char *out)
{
    unsigned char r[32];
    int n = 0;

    while (n < PIN_LEN) {
        if (getrandom(r, sizeof(r), 0) != (ssize_t)sizeof(r))
            return -1;
        for (size_t i = 0; i < sizeof(r) && n < PIN_LEN; i++)
            if (r[i] < 250)
                out[n++] = (char)('0' + r[i] % 10);
    }
    out[PIN_LEN] = '\0';
    return run("set", dev, out);
}

int pin_clear(const char *dev)
{
    return run("clear", dev, NULL);
}
