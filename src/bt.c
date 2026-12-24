#include "bt.h"

#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define BT_CTL "bt-device-ctl"
#define BT_DIR "/tmp"
#define BT_KEEP_AWAKE "/etc/seamless-point/bt-keep-awake.conf"

extern char **environ;

#define BT_QUEUE 4

static pid_t child = -1;
static pid_t scan_child = -1;
static struct {
    char cmd[16];
    char arg[24];
} queue[BT_QUEUE];
static int queued;

static const char *env_or(const char *name, const char *def)
{
    const char *v = getenv(name);
    return (v && *v) ? v : def;
}

static FILE *open_file(const char *name)
{
    char path[256];

    snprintf(path, sizeof(path), "%s/%s", env_or("BT_DEVICE_DIR", BT_DIR), name);
    return fopen(path, "r");
}

// MAC \t NUMBER \t NAME [\t BATTERY [\t READY]], the number is the connected flag or the RSSI
static int read_devices(const char *file, bool paired, struct bt_dev *out, int max)
{
    FILE *f = open_file(file);
    char line[160];
    int n = 0;

    if (!f)
        return 0;
    while (n < max && fgets(line, sizeof(line), f)) {
        char *num, *name, *bat, *ready;

        line[strcspn(line, "\r\n")] = '\0';
        if (!(num = strchr(line, '\t')) || !(name = strchr(num + 1, '\t')))
            continue;
        *num++ = '\0';
        *name++ = '\0';
        if (strlen(line) != 17)
            continue;
        bat = strchr(name, '\t');
        if (bat)
            *bat++ = '\0';
        ready = bat ? strchr(bat, '\t') : NULL;
        if (ready)
            *ready++ = '\0';
        memset(&out[n], 0, sizeof(out[n]));
        out[n].battery = bat ? atoi(bat) : -1;
        memcpy(out[n].mac, line, 17);
        snprintf(out[n].name, sizeof(out[n].name), "%s", name);
        out[n].rssi = atoi(num);
        out[n].connected = paired && out[n].rssi == 1;
        // Old helper records have no explicit readiness field and retain their old behavior.
        out[n].ready = paired && (ready ? atoi(ready) == 1 : out[n].connected);
        out[n].paired = paired;
        n++;
    }
    fclose(f);
    return n;
}

int bt_paired(struct bt_dev *out, int max)
{
    return read_devices("bt-paired", true, out, max);
}

int bt_found(struct bt_dev *out, int max)
{
    return read_devices("bt-found", false, out, max);
}

enum bt_pair bt_pair_state(const char *mac, int *step)
{
    FILE *f = open_file("bt-state");
    char kind[8], m[24];
    int s = 0;
    enum bt_pair r = BT_PAIR_NONE;

    *step = 0;
    if (!f)
        return r;
    if (fscanf(f, "%7s %23s %d", kind, m, &s) >= 2 && !strcasecmp(m, mac)) {
        *step = s;
        if (!strcmp(kind, "pair"))
            r = BT_PAIR_RUNNING;
        else if (!strcmp(kind, "ok"))
            r = BT_PAIR_OK;
        else if (!strcmp(kind, "fail"))
            r = BT_PAIR_FAIL;
    }
    fclose(f);
    return r;
}

static pid_t spawn(const char *cmd, const char *arg)
{
    const char *ctl = env_or("BT_DEVICE_CTL", BT_CTL);
    char *argv[] = { (char *)ctl, (char *)cmd, arg[0] ? (char *)arg : NULL, NULL };
    pid_t pid;

    if (posix_spawnp(&pid, ctl, NULL, NULL, argv, environ) != 0)
        return -1;
    return pid;
}

bool bt_keep_awake(const char *dev)
{
    FILE *f = fopen(env_or("BT_KEEP_AWAKE_CONF", BT_KEEP_AWAKE), "r");
    char line[32];
    bool on = false;

    if (!f)
        return false;
    while (!on && fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        on = !strcmp(line, dev);
    }
    fclose(f);
    return on;
}

bool bt_scanning(void)
{
    if (scan_child >= 0 && waitpid(scan_child, NULL, WNOHANG) != 0)
        scan_child = -1;
    return scan_child >= 0;
}

void bt_scan(const char *seconds)
{
    if (!bt_scanning())
        scan_child = spawn("scan", seconds);
}

void bt_scan_stop(void)
{
    if (bt_scanning())
        kill(scan_child, SIGTERM);
}

bool bt_busy(void)
{
    if (child >= 0 && waitpid(child, NULL, WNOHANG) != 0)
        child = -1;
    if (child < 0 && queued && (strcmp(queue[0].cmd, "pair") || !bt_scanning())) {
        child = spawn(queue[0].cmd, queue[0].arg);
        memmove(&queue[0], &queue[1], sizeof(queue[0]) * (size_t)(--queued));
    }
    return child >= 0 || queued;
}

void bt_run(const char *cmd, const char *arg)
{
    char path[256];

    // A new pairing must not see the result of an older one
    if (!strcmp(cmd, "pair")) {
        snprintf(path, sizeof(path), "%s/bt-state", env_or("BT_DEVICE_DIR", BT_DIR));
        unlink(path);
    }
    // A full queue drops the oldest, list runs are the only ones that pile up
    if (queued == BT_QUEUE)
        memmove(&queue[0], &queue[1], sizeof(queue[0]) * (size_t)(--queued));
    snprintf(queue[queued].cmd, sizeof(queue[queued].cmd), "%s", cmd);
    snprintf(queue[queued].arg, sizeof(queue[queued].arg), "%s", arg ? arg : "");
    queued++;
    bt_busy();
}
