#include "keys.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#define KEYS_MAX 8
#define KEYS_USB "usbsound_control_"
#define KEYS_AVRCP " (AVRCP)"

struct source {
    int fd;
    char node[32];
    char name[80];
    bool bt;
};

static struct source sources[KEYS_MAX];
static int nsources;
static struct timespec dir_mtime;
static bool scanned;

static const char *dir(void)
{
    const char *d = getenv("SP_INPUT_DIR");
    return (d && *d) ? d : "/dev/input";
}

static bool known(const char *node)
{
    for (int i = 0; i < nsources; i++)
        if (!strcmp(sources[i].node, node))
            return true;
    return false;
}

// usb: reached through the udev link of the USB headset, else only an AVRCP device is kept
static void add(const char *node, bool usb)
{
    struct source *s;
    char path[PATH_MAX], name[80] = "";
    size_t n, sn = strlen(KEYS_AVRCP);
    bool bt;
    int fd;

    if (nsources == KEYS_MAX || known(node))
        return;
    snprintf(path, sizeof(path), "%s/%s", dir(), node);
    fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return;
    if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) < 0)
        name[0] = '\0';
    n = strlen(name);
    bt = !usb && n > sn && !strcmp(name + n - sn, KEYS_AVRCP);
    if (!usb && !bt) {
        close(fd);
        return;
    }
    if (bt)
        name[n - sn] = '\0';
    s = &sources[nsources++];
    s->fd = fd;
    s->bt = bt;
    snprintf(s->node, sizeof(s->node), "%s", node);
    snprintf(s->name, sizeof(s->name), "%s", name);
    fprintf(stderr, "seamless-point-ui: keys of %s '%s' on %s\n", bt ? "Bluetooth" : "USB", name, node);
}

static void scan(void)
{
    DIR *d = opendir(dir());
    struct dirent *e;

    if (!d)
        return;
    while ((e = readdir(d))) {
        char link[PATH_MAX], target[PATH_MAX];

        if (!strncmp(e->d_name, KEYS_USB, strlen(KEYS_USB))) {
            const char *base;

            snprintf(link, sizeof(link), "%s/%s", dir(), e->d_name);
            if (!realpath(link, target))
                continue;
            base = strrchr(target, '/');
            add(base ? base + 1 : target, true);
        } else if (!strncmp(e->d_name, "event", 5)) {
            add(e->d_name, false);
        }
    }
    closedir(d);
}

void keys_poll(keys_cb cb)
{
    struct stat st;

    // Nodes and udev links come and go with the directory's mtime
    if (stat(dir(), &st) == 0 && (!scanned || st.st_mtim.tv_sec != dir_mtime.tv_sec ||
                                  st.st_mtim.tv_nsec != dir_mtime.tv_nsec)) {
        scanned = true;
        dir_mtime = st.st_mtim;
        scan();
    }
    for (int i = 0; i < nsources;) {
        struct source *s = &sources[i];
        struct input_event ev;
        ssize_t r;

        while ((r = read(s->fd, &ev, sizeof(ev))) == (ssize_t)sizeof(ev))
            if (ev.type == EV_KEY && ev.value > 0)
                cb(s->bt ? s->name : NULL, s->bt, ev.code, ev.value);
        if (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            fprintf(stderr, "seamless-point-ui: keys of '%s' gone (%s)\n", s->name, s->node);
            close(s->fd);
            *s = sources[--nsources];
            // Its node name may already belong to a new device
            scanned = false;
            continue;
        }
        i++;
    }
}
