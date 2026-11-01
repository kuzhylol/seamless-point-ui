#include "airplay.h"

#include <dirent.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>

#define AIRPLAY_CONF "/etc/seamless-point/airplay.conf"
#define AIRPLAY_CTL "airplay-version-ctl"
#define AIRPLAY_ENV_DIR "/tmp"
#define AIRPLAY_DEFAULT "v2"
#define AIRPLAY_PROC_NET "/proc/net"
// shairport-sync RTSP ports of the USB instances, the Bluetooth ones are in their env file
#define AIRPLAY_USB_PORT_V1 5000
#define AIRPLAY_USB_PORT_V2 7000
#define AIRPLAY_CLIENTS_MAX 8

extern char **environ;

static pid_t child = -1;
static char busy_dev[32];

static const char *env_or(const char *name, const char *def)
{
    const char *v = getenv(name);
    return (v && *v) ? v : def;
}

static bool valid_id(const char *s, size_t n)
{
    if (n == 0 || n >= sizeof(((struct airplay_dev *)0)->id))
        return false;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9')))
            return false;
    return true;
}

static void chomp(char *s)
{
    s[strcspn(s, "\r\n")] = '\0';
}

const char *airplay_get(const char *dev)
{
    // Same rules as airplay-version-ctl: last valid line wins, DEV overrides AIRPLAY
    FILE *f = fopen(env_or("AIRPLAY_VERSION_CONF", AIRPLAY_CONF), "r");
    const char *def = NULL, *own = NULL;
    char line[96];

    if (!f)
        return AIRPLAY_DEFAULT;
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '=');
        const char *v;

        chomp(line);
        if (!eq)
            continue;
        *eq = '\0';
        if (!strcmp(eq + 1, "v1"))
            v = "v1";
        else if (!strcmp(eq + 1, "v2"))
            v = "v2";
        else
            continue;
        if (!strcmp(line, "AIRPLAY"))
            def = v;
        else if (dev && !strcmp(line, dev))
            own = v;
    }
    fclose(f);
    return own ? own : def ? def : AIRPLAY_DEFAULT;
}

int airplay_set(const char *dev, const char *version)
{
    const char *ctl = env_or("AIRPLAY_VERSION_CTL", AIRPLAY_CTL);
    char *argv[] = { (char *)ctl, "set", (char *)dev, (char *)version, NULL };

    if (!dev || !valid_id(dev, strlen(dev)) || (strcmp(version, "v1") && strcmp(version, "v2")))
        return -1;
    if (airplay_busy())
        return -1;
    if (posix_spawnp(&child, ctl, NULL, NULL, argv, environ) != 0) {
        child = -1;
        return -1;
    }
    snprintf(busy_dev, sizeof(busy_dev), "%s", dev);
    return 0;
}

const char *airplay_busy(void)
{
    if (child < 0)
        return NULL;
    if (waitpid(child, NULL, WNOHANG) == 0)
        return busy_dev;
    child = -1;
    return NULL;
}

// Copy an env value without quotes and the leading emoji, the fonts can't render it
static void env_value(const char *v, char *out, size_t n)
{
    size_t len;

    while (*v == '"' || *v == '\'' || *v == ' ' || (unsigned char)*v >= 0x80)
        v++;
    len = strlen(v);
    while (len && (v[len - 1] == '"' || v[len - 1] == '\'' || v[len - 1] == ' '))
        len--;
    if (len >= n)
        len = n - 1;
    memcpy(out, v, len);
    out[len] = '\0';
}

// Name and USB card from the env file written by bt-interface.sh or usb-interface.sh,
// plus the RTSP port (PORT="--port N") of the receiver version the file is for
static void read_env(const char *path, struct airplay_dev *d, unsigned *port)
{
    FILE *f = fopen(path, "r");
    char line[160];

    if (!f)
        return;
    while (fgets(line, sizeof(line), f)) {
        chomp(line);
        if (port && !strncmp(line, "PORT=", 5) && sscanf(line + 5, "\"--port %u", port) != 1)
            *port = 0;
        if (!d->name[0] && !strncmp(line, "DEVICE_NAME=", 12))
            env_value(line + 12, d->name, sizeof(d->name));
        else if (!d->name[0] && !strncmp(line, "USB_DEV_NAME=", 13))
            env_value(line + 13, d->name, sizeof(d->name));
        else if (!d->card[0] && !strncmp(line, "USB_ID=", 7))
            env_value(line + 7, d->card, sizeof(d->card));
    }
    fclose(f);
}

static int dev_cmp(const void *a, const void *b)
{
    const struct airplay_dev *x = a, *y = b;

    if (x->bt != y->bt)
        return x->bt ? 1 : -1;
    return strcmp(x->id, y->id);
}

// Distinct remote addresses with an established TCP connection to port
static int clients_on(unsigned port)
{
    static const char *const files[] = { "tcp", "tcp6" };
    char seen[AIRPLAY_CLIENTS_MAX][40];
    int n = 0;

    if (!port)
        return 0;
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        char path[256], line[256], rem[40];
        unsigned lport, st;
        FILE *f;

        snprintf(path, sizeof(path), "%s/%s", env_or("AIRPLAY_PROC_NET", AIRPLAY_PROC_NET), files[i]);
        if (!(f = fopen(path, "r")))
            continue;
        while (fgets(line, sizeof(line), f)) {
            int k;

            // "sl: local:port remote:port st ...", hex, 01 is ESTABLISHED
            if (sscanf(line, " %*d: %*[0-9A-Fa-f]:%x %39[0-9A-Fa-f]:%*x %x", &lport, rem, &st) != 3 ||
                lport != port || st != 0x01)
                continue;
            for (k = 0; k < n && strcmp(seen[k], rem); k++)
                ;
            if (k == n && n < AIRPLAY_CLIENTS_MAX)
                snprintf(seen[n++], sizeof(seen[0]), "%s", rem);
        }
        fclose(f);
    }
    return n;
}

static unsigned rtsp_port(const struct airplay_dev *d, const char *dir)
{
    const char *v = airplay_get(d->id);
    struct airplay_dev scratch = { 0 };
    char path[512];
    unsigned port = 0;

    snprintf(path, sizeof(path), "%s/%s-%s-extraopts.env", dir, v, d->id);
    read_env(path, &scratch, &port);
    if (!port && !d->bt)
        port = strcmp(v, "v1") ? AIRPLAY_USB_PORT_V2 : AIRPLAY_USB_PORT_V1;
    return port;
}

int airplay_devices(struct airplay_dev *out, int max)
{
    const char *dir = env_or("AIRPLAY_ENV_DIR", AIRPLAY_ENV_DIR);
    DIR *d = opendir(dir);
    struct dirent *e;
    int n = 0;

    if (!d)
        return 0;
    // Env files are v1-ID-extraopts.env or v2-ID-extraopts.env while a device is connected
    while ((e = readdir(d)) && n < max) {
        const char *s = e->d_name, *end = strstr(s, "-extraopts.env");
        char path[512];
        size_t len;
        int i;

        if (strncmp(s, "v1-", 3) && strncmp(s, "v2-", 3))
            continue;
        if (!end || strcmp(end, "-extraopts.env"))
            continue;
        len = (size_t)(end - (s + 3));
        if (!valid_id(s + 3, len))
            continue;
        for (i = 0; i < n; i++)
            if (strlen(out[i].id) == len && !strncmp(out[i].id, s + 3, len))
                break;
        // Both v1 and v2 files can exist during a switch, keep the one with a name
        if (i < n && out[i].name[0])
            continue;
        if (i == n) {
            memset(&out[n], 0, sizeof(out[n]));
            memcpy(out[n].id, s + 3, len);
            out[n].id[len] = '\0';
            out[n].bt = strcmp(out[n].id, "usb") != 0;
            n++;
        }
        snprintf(path, sizeof(path), "%s/%s", dir, s);
        read_env(path, &out[i], NULL);
    }
    closedir(d);
    for (int i = 0; i < n; i++) {
        if (!out[i].name[0])
            snprintf(out[i].name, sizeof(out[i].name), "%s", out[i].bt ? "Bluetooth Speaker" : "Headphones");
        out[i].clients = clients_on(rtsp_port(&out[i], dir));
    }
    qsort(out, (size_t)n, sizeof(*out), dev_cmp);
    return n;
}
