#include "meta.h"

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define META_DIR "/tmp/sp-meta"
// Largest item kept in the buffer (base64 text), covers are far smaller
#define META_MAX_ITEM (8 * 1024 * 1024)
#define META_READ_CHUNK 65536

#define FOURCC(a, b, c, d) \
    ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))
#define SSNC FOURCC('s', 's', 'n', 'c')
#define PBEG FOURCC('p', 'b', 'e', 'g')
#define PRSM FOURCC('p', 'r', 's', 'm')
#define PEND FOURCC('p', 'e', 'n', 'd')
#define PICT FOURCC('P', 'I', 'C', 'T')

struct pipe {
    char id[sizeof(((struct airplay_dev *)0)->id)];
    int fd;
    bool used;
    bool seen;
    // Text read but not parsed yet, always NUL terminated
    char *buf;
    size_t len;
    size_t cap;
    bool playing;
    unsigned long started;
    uint8_t *cover;
    size_t cover_len;
    unsigned cover_serial;
};

static struct pipe pipes[AIRPLAY_DEV_MAX];
static const struct pipe *shown;
static unsigned shown_cover_serial;
static unsigned serial;

static unsigned long now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long)ts.tv_sec * 1000UL + (unsigned long)ts.tv_nsec / 1000000UL;
}

static const char *meta_dir(void)
{
    const char *d = getenv("SP_META_DIR");
    return (d && *d) ? d : META_DIR;
}

static void pipe_close(struct pipe *p)
{
    if (p->fd >= 0)
        close(p->fd);
    free(p->buf);
    free(p->cover);
    if (shown == p)
        shown = NULL;
    memset(p, 0, sizeof(*p));
    p->fd = -1;
}

// The interface scripts create the FIFO before starting shairport-sync. Create it
// here too, but never open a regular file: shairport-sync makes one if the FIFO is missing.
static void pipe_open(struct pipe *p)
{
    char path[256];
    struct stat st;

    snprintf(path, sizeof(path), "%s/%s", meta_dir(), p->id);
    if (stat(path, &st) < 0) {
        mkdir(meta_dir(), 0755);
        if (mkfifo(path, 0600) < 0 && errno != EEXIST)
            return;
    } else if (!S_ISFIFO(st.st_mode)) {
        return;
    }
    // O_NONBLOCK: opening succeeds without a writer, reads never block
    p->fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
}

static int b64(int c)
{
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 26;
    if (c >= '0' && c <= '9')
        return c - '0' + 52;
    if (c == '+')
        return 62;
    if (c == '/')
        return 63;
    return -1;
}

// Decode base64 text, skipping whitespace and padding. Returns a malloc'd buffer.
static uint8_t *b64_decode(const char *s, size_t n, size_t *out_len)
{
    uint8_t *out = malloc(n / 4 * 3 + 3);
    uint32_t acc = 0;
    int bits = 0;
    size_t o = 0;

    if (!out)
        return NULL;
    for (size_t i = 0; i < n; i++) {
        int v = b64((unsigned char)s[i]);

        if (v < 0)
            continue;
        acc = acc << 6 | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[o++] = (uint8_t)(acc >> bits);
        }
    }
    *out_len = o;
    return out;
}

// One complete "<item>...</item>" in item (NUL terminated)
static void handle_item(struct pipe *p, const char *item)
{
    unsigned type, code, length;
    const char *it = strstr(item, "<item>");

    if (!it || sscanf(it, "<item><type>%x</type><code>%x</code><length>%u</length>", &type, &code,
                      &length) != 3)
        return;
    if (type != SSNC)
        return;
    switch (code) {
    case PBEG:
        p->playing = true;
        p->started = now_ms();
        break;
    case PRSM:
        if (!p->playing) {
            p->playing = true;
            p->started = now_ms();
        }
        break;
    case PEND:
        // Keep the cover: AirPlay 2 only sends artwork again when it changes
        p->playing = false;
        break;
    case PICT: {
        const char *d = strstr(it, "<data encoding=\"base64\">");
        const char *e = d ? strstr(d, "</data>") : NULL;
        size_t n = 0;
        uint8_t *img;

        if (!e || length == 0)
            break;
        d += strlen("<data encoding=\"base64\">");
        img = b64_decode(d, (size_t)(e - d), &n);
        if (!img || n == 0) {
            free(img);
            break;
        }
        free(p->cover);
        p->cover = img;
        p->cover_len = n;
        p->cover_serial++;
        break;
    }
    default:
        break;
    }
}

static void parse(struct pipe *p)
{
    for (;;) {
        char *end = strstr(p->buf, "</item>");
        size_t item_len;
        char saved;

        if (!end) {
            // A writer that went away mid-item, or garbage: drop it
            if (p->len > META_MAX_ITEM)
                p->len = 0, p->buf[0] = '\0';
            return;
        }
        item_len = (size_t)(end - p->buf) + strlen("</item>");
        saved = p->buf[item_len];
        p->buf[item_len] = '\0';
        handle_item(p, p->buf);
        p->buf[item_len] = saved;
        memmove(p->buf, p->buf + item_len, p->len - item_len + 1);
        p->len -= item_len;
    }
}

static void drain(struct pipe *p)
{
    for (;;) {
        ssize_t r;

        if (p->cap - p->len < META_READ_CHUNK + 1) {
            size_t cap = p->cap ? p->cap * 2 : META_READ_CHUNK * 2;
            char *b = realloc(p->buf, cap);

            if (!b)
                return;
            p->buf = b;
            p->cap = cap;
        }
        r = read(p->fd, p->buf + p->len, META_READ_CHUNK);
        if (r <= 0)
            return; // EAGAIN: nothing more now. 0: no writer at the moment.
        p->len += (size_t)r;
        p->buf[p->len] = '\0';
        parse(p);
    }
}

static struct pipe *slot(const char *id)
{
    struct pipe *free_slot = NULL;

    for (int i = 0; i < AIRPLAY_DEV_MAX; i++) {
        if (pipes[i].used && !strcmp(pipes[i].id, id))
            return &pipes[i];
        if (!pipes[i].used && !free_slot)
            free_slot = &pipes[i];
    }
    if (free_slot) {
        memset(free_slot, 0, sizeof(*free_slot));
        free_slot->fd = -1;
        free_slot->used = true;
        snprintf(free_slot->id, sizeof(free_slot->id), "%s", id);
    }
    return free_slot;
}

void meta_poll(const struct airplay_dev *devs, int n)
{
    for (int i = 0; i < AIRPLAY_DEV_MAX; i++)
        pipes[i].seen = false;
    for (int i = 0; i < n; i++) {
        struct pipe *p;

        // Only AirPlay 2 instances are built with metadata
        if (strcmp(airplay_get(devs[i].id), "v2"))
            continue;
        if (!(p = slot(devs[i].id)))
            continue;
        p->seen = true;
        if (p->fd < 0)
            pipe_open(p);
        if (p->fd >= 0)
            drain(p);
    }
    for (int i = 0; i < AIRPLAY_DEV_MAX; i++)
        if (pipes[i].used && !pipes[i].seen)
            pipe_close(&pipes[i]);
}

const uint8_t *meta_cover(size_t *len, unsigned *out_serial)
{
    const struct pipe *best = NULL;

    // The device that started playing first wins, until it stops
    for (int i = 0; i < AIRPLAY_DEV_MAX; i++) {
        const struct pipe *p = &pipes[i];

        if (p->used && p->playing && p->cover_len && (!best || p->started < best->started))
            best = p;
    }
    if (best != shown || (best && best->cover_serial != shown_cover_serial)) {
        shown = best;
        shown_cover_serial = best ? best->cover_serial : 0;
        serial++;
    }
    *out_serial = serial;
    *len = best ? best->cover_len : 0;
    return best ? best->cover : NULL;
}
