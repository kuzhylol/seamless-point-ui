#include "meta.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#if SP_UI_PLIST
#include <plist/plist.h>
#endif

#include "dacp.h"

#define META_DIR "/tmp/sp-meta"
// Largest item kept in the buffer (base64 text), covers are far smaller
#define META_MAX_ITEM (8 * 1024 * 1024)
#define META_READ_CHUNK 65536
// prgr carries RTP timestamps at this rate
#define META_RTP_RATE 44100.0
// After pend the cover stays until aend (shairport's active_state_timeout, 10 s by default)
// or this long, so a stop between two tracks never shows the idle screen
#define META_STOP_GRACE_MS 15000
// A session ends when its sender's connection is gone this long, a track change reconnects sooner
#define META_GONE_MS 3000

#define FOURCC(a, b, c, d) \
    ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))
#define SSNC FOURCC('s', 's', 'n', 'c')
#define CORE FOURCC('c', 'o', 'r', 'e')
#define PBEG FOURCC('p', 'b', 'e', 'g')
#define PRSM FOURCC('p', 'r', 's', 'm')
#define PRES FOURCC('p', 'r', 'e', 's')
#define PAUS FOURCC('p', 'a', 'u', 's')
#define PEND FOURCC('p', 'e', 'n', 'd')
#define AEND FOURCC('a', 'e', 'n', 'd')
#define PICT FOURCC('P', 'I', 'C', 'T')
#define PRGR FOURCC('p', 'r', 'g', 'r')
#define COPL FOURCC('c', 'o', 'p', 'l')
#define CLIP FOURCC('c', 'l', 'i', 'p')
#define ACRE FOURCC('a', 'c', 'r', 'e')
#define DAPO FOURCC('d', 'a', 'p', 'o')
#define DAID FOURCC('d', 'a', 'i', 'd')
#define MINM FOURCC('m', 'i', 'n', 'm')
#define ASAR FOURCC('a', 's', 'a', 'r')
#define ASTM FOURCC('a', 's', 't', 'm')
#define CONN FOURCC('c', 'o', 'n', 'n')
#define DISC FOURCC('d', 'i', 's', 'c')
#define CMOD FOURCC('c', 'm', 'o', 'd')
#define SNAM FOURCC('s', 'n', 'a', 'm')
#define SNUA FOURCC('s', 'n', 'u', 'a')
#define CDID FOURCC('c', 'd', 'i', 'd')
#define PVOL FOURCC('p', 'v', 'o', 'l')
#define PINR FOURCC('p', 'i', 'n', 'r')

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
    // Stopped by pend, still shown until a complete stop
    bool lingering;
    unsigned long stopped_at;
    uint8_t *cover;
    size_t cover_len;
    unsigned cover_serial;
    struct meta_now now;
    // Pause from RTSP (paus/pres) and the rate from the now playing info, both stop the clock
    bool rtsp_paused;
    bool rate_known;
    double rate;
    // DACP remote control of the source
    char clip[64];
    char acre[32];
    unsigned dapo;
    // Which DACP items were logged in this session
    unsigned dacp_logged;
    // A sender's session is open, everything above belongs to it
    bool session;
    // Its connection was counted, and since when it is gone (0 while there)
    bool had_client;
    unsigned long gone_at;
    // Name or model arrived since the last conn: AirPlay 2 sends them in the first SETUP, before conn
    bool host_fresh;
    // The sender's name, kept across sessions of the same device until the sender leaves
    char sender[64];
};

static struct pipe pipes[AIRPLAY_DEV_MAX];
static const struct pipe *shown;
// Picked by meta_select(), wins over the automatic pick while it plays
static const struct pipe *selected;
// The pick was made before any cover arrived: it stays while the session lasts, until a cover comes
static bool selected_bare;
static unsigned shown_cover_serial;
static unsigned serial;
static char last_id[sizeof(((struct airplay_dev *)0)->id)];
static unsigned activity;
static unsigned pin_asked;
static char pin_id[sizeof(((struct airplay_dev *)0)->id)];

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

// Command FIFO of an AirPlay 2 instance: shairport-sync-v2 reads it, the interface scripts create it
static void ctl_path(const struct pipe *p, char *path, size_t size)
{
    snprintf(path, size, "%s/%s.remote", meta_dir(), p->id);
}
// Open it for a command, -1 when no instance reads it (v1, stopped or absent)
static int ctl_open(const struct pipe *p)
{
    char path[256];
    ctl_path(p, path, sizeof(path));
    return open(path, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
}
static bool ctl_ready(const struct pipe *p)
{
    int fd = ctl_open(p);
    if (fd < 0)
        return false;
    close(fd);
    return true;
}
static bool dacp_complete(const struct pipe *p)
{
    return p->clip[0] && p->acre[0] && p->dapo;
}
static void pipe_close(struct pipe *p)
{
    if (p->fd >= 0)
        close(p->fd);
    free(p->buf);
    free(p->cover);
    if (shown == p)
        shown = NULL;
    if (selected == p)
        selected = NULL;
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

// Decode base64 text, skipping whitespace and padding. Returns a malloc'd buffer
// with a NUL after the data, so text items can be used as strings.
static uint8_t *b64_decode(const char *s, size_t n, size_t *out_len)
{
    uint8_t *out = malloc(n / 4 * 3 + 4);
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
    out[o] = '\0';
    *out_len = o;
    return out;
}

// Copy a text item, dropping control characters
static void set_text(char *dst, size_t size, const uint8_t *src, size_t n)
{
    size_t o = 0;

    for (size_t i = 0; i < n && o + 1 < size; i++)
        if (src[i] >= 0x20 && src[i] != 0x7f)
            dst[o++] = (char)src[i];
    dst[o] = '\0';
}

static double position(const struct pipe *p, unsigned long t)
{
    double pos = p->now.elapsed;

    if (!p->now.paused)
        pos += (double)(t - p->now.at) / 1000.0 * (p->rate_known ? p->rate : 1.0);
    if (p->now.duration > 0 && pos > p->now.duration)
        pos = p->now.duration;
    return pos < 0 ? 0 : pos;
}

// Freeze the clock at the current position, then apply a pause or rate change
static void clock_update(struct pipe *p)
{
    unsigned long t = now_ms();

    p->now.elapsed = position(p, t);
    p->now.at = t;
    p->now.paused = p->rtsp_paused || (p->rate_known && p->rate <= 0);
}

static void set_elapsed(struct pipe *p, double elapsed)
{
    p->now.elapsed = elapsed;
    p->now.at = now_ms();
    p->now.has_elapsed = true;
}

// Log a DACP item once per session, to see on the device which one never arrives
static void dacp_log(struct pipe *p, unsigned bit, const char *what, const char *text)
{
    if (p->dacp_logged & bit)
        return;
    p->dacp_logged |= bit;
    fprintf(stderr, "seamless-point-ui: %s dacp %s %s\n", p->id, what, text);
}
// Drop the session's cover, text, sender and play state. The DACP details only go with
// dacp: a new connection may send acre before its conn.
static void session_end(struct pipe *p, const char *why, bool dacp)
{
    if (p->session)
        fprintf(stderr, "seamless-point-ui: %s session ended (%s)\n", p->id, why);
    free(p->cover);
    p->cover = NULL;
    if (p->cover_len)
        p->cover_serial++;
    p->cover_len = 0;
    memset(&p->now, 0, sizeof(p->now));
    p->playing = false;
    p->lingering = false;
    p->rtsp_paused = false;
    p->rate_known = false;
    p->session = false;
    p->had_client = false;
    p->gone_at = 0;
    // The route (dacp or ap2) is chosen again by the next session
    p->dacp_logged &= ~(16u | 32u);
    if (dacp) {
        p->clip[0] = p->acre[0] = '\0';
        p->dapo = 0;
        p->dacp_logged = 0;
    }
    p->host_fresh = false;
    if (selected == p)
        selected = NULL;
}

// Items of a sender's session. disc, aend, dapo and acre never open one.
static bool session_item(uint32_t code)
{
    switch (code) {
    case CONN:
    case CLIP:
    case SNAM:
    case SNUA:
    case CMOD:
    case CDID:
    case PBEG:
    case PRSM:
    case PRES:
    case PICT:
    case PRGR:
    case COPL:
        return true;
    default:
        return false;
    }
}

static void host_set(struct pipe *p, char *dst, size_t size, const char *what, const uint8_t *data, size_t n)
{
    if (!data)
        return;
    set_text(dst, size, data, n);
    p->host_fresh = true;
    fprintf(stderr, "seamless-point-ui: %s sender %s '%s'\n", p->id, what, dst);
}

#if SP_UI_PLIST
static bool plist_real(plist_t dict, const char *key, double *v)
{
    plist_t n = plist_dict_get_item(dict, key);

    if (!n || plist_get_node_type(n) != PLIST_REAL)
        return false;
    plist_get_real_val(n, v);
    return true;
}

static bool plist_str_is(plist_t dict, const char *key, const char *want)
{
    plist_t n = plist_dict_get_item(dict, key);
    const char *s;

    if (!n || plist_get_node_type(n) != PLIST_STRING)
        return false;
    s = plist_get_string_ptr(n, NULL);
    return s && !strcmp(s, want);
}

// AirPlay 2 now playing info: POST /command with updateMRNowPlayingInfo, the same
// fields shairport-sync's metadata hub reads (elapsed time, rate and duration)
static void handle_copl(struct pipe *p, const uint8_t *data, size_t n)
{
    plist_t root = NULL, params, npi;
    double v;

    if (n > UINT32_MAX || plist_from_memory((const char *)data, (uint32_t)n, &root, NULL) != PLIST_ERR_SUCCESS)
        return;
    if (!root || plist_get_node_type(root) != PLIST_DICT || !plist_str_is(root, "type", "updateMRNowPlayingInfo"))
        goto done;
    params = plist_dict_get_item(root, "params");
    if (!params || plist_get_node_type(params) != PLIST_DICT || !plist_str_is(params, "type", "npi-text"))
        goto done;
    npi = plist_dict_get_item(params, "params");
    if (!npi || plist_get_node_type(npi) != PLIST_DICT)
        goto done;
    clock_update(p);
    if (plist_str_is(params, "mergePolicy", "replace")) {
        // A new item: everything not in it is unknown again
        p->now.has_elapsed = false;
        p->now.duration = 0;
        p->now.title[0] = p->now.artist[0] = '\0';
        p->rate_known = false;
    }
    if (plist_real(npi, "kMRMediaRemoteNowPlayingInfoPlaybackRate", &v)) {
        p->rate = v;
        p->rate_known = true;
    }
    if (plist_real(npi, "kMRMediaRemoteNowPlayingInfoDuration", &v) && v > 0)
        p->now.duration = v;
    if (plist_real(npi, "kMRMediaRemoteNowPlayingInfoElapsedTime", &v) && v >= 0)
        set_elapsed(p, v);
    clock_update(p);
done:
    plist_free(root);
}
#endif

static void handle_ssnc(struct pipe *p, uint32_t code, const uint8_t *data, size_t n)
{
    unsigned start, cur, end;
    char ip[sizeof(p->clip)];

    // A new sender: nothing of the last one shows before its own items arrive.
    // Its own name and model, sent just before conn, are kept.
    if (code == CONN && data && p->session && p->clip[0]) {
        set_text(ip, sizeof(ip), data, n);
        if (!strcmp(ip, p->clip)) {
            // Same sender, next track: the cover and the sender stay, the track starts over
            p->now.has_elapsed = false;
            p->now.elapsed = 0;
            p->now.duration = 0;
            p->now.title[0] = p->now.artist[0] = '\0';
            p->rate_known = false;
            p->host_fresh = false;
            code = 0;
        }
    }
    if (code == CONN) {
        char name[sizeof(p->now.host_name)], model[sizeof(p->now.host_model)], agent[sizeof(p->now.host_agent)];
        bool fresh = p->host_fresh;

        memcpy(name, p->now.host_name, sizeof(name));
        memcpy(model, p->now.host_model, sizeof(model));
        memcpy(agent, p->now.host_agent, sizeof(agent));
        // A different sender replaced the last one: its name goes too, unless it sent its own
        if (p->session && !fresh)
            p->sender[0] = '\0';
        session_end(p, "new connection", false);
        if (fresh) {
            memcpy(p->now.host_name, name, sizeof(name));
            memcpy(p->now.host_model, model, sizeof(model));
            memcpy(p->now.host_agent, agent, sizeof(agent));
        }
    }
    if (session_item(code))
        p->session = true;
    if (code == PVOL || code == PAUS || code == PRSM || code == PRES)
        activity++;
    if (code == PINR) {
        snprintf(pin_id, sizeof(pin_id), "%s", p->id);
        pin_asked++;
    }
    switch (code) {
    case PBEG:
        // A new stream right after the last one keeps its place in the order
        if (!p->lingering)
            p->started = now_ms();
        p->playing = true;
        p->lingering = false;
        p->rtsp_paused = false;
        clock_update(p);
        break;
    case PRSM:
    case PRES:
        if (!p->playing) {
            if (!p->lingering)
                p->started = now_ms();
            p->playing = true;
            p->lingering = false;
        }
        p->rtsp_paused = false;
        clock_update(p);
        break;
    case PAUS:
        p->rtsp_paused = true;
        clock_update(p);
        break;
    case PEND:
        // Keep the cover: AirPlay 2 only sends artwork again when it changes
        p->playing = false;
        // Frozen until the next stream starts
        p->rtsp_paused = true;
        p->lingering = true;
        p->stopped_at = now_ms();
        clock_update(p);
        break;
    case AEND:
        // Nothing played for active_state_timeout after a stop: the session is over.
        // A pause also ends activity, a paused sender keeps its cover.
        if (!p->playing) {
            session_end(p, "aend", true);
            break;
        }
        p->lingering = false;
        break;
    case DISC:
        // AirPlay 2 sender gone, but not the late disc of a sender that was replaced
        if (data)
            set_text(ip, sizeof(ip), data, n);
        if (!data || !p->clip[0] || !strcmp(ip, p->clip)) {
            session_end(p, "disconnect", true);
            p->sender[0] = '\0';
        }
        break;
    case SNAM:
        host_set(p, p->now.host_name, sizeof(p->now.host_name), "name", data, n);
        if (data)
            set_text(p->sender, sizeof(p->sender), data, n);
        break;
    case CMOD:
        host_set(p, p->now.host_model, sizeof(p->now.host_model), "model", data, n);
        break;
    case SNUA:
        host_set(p, p->now.host_agent, sizeof(p->now.host_agent), "agent", data, n);
        break;
    case PICT:
        if (!data || n == 0)
            break;
        free(p->cover);
        p->cover = malloc(n);
        if (!p->cover) {
            p->cover_len = 0;
            break;
        }
        memcpy(p->cover, data, n);
        p->cover_len = n;
        p->cover_serial++;
        break;
    case PRGR:
        // "start/current/end" RTP timestamps, unsigned differences survive wrapping
        if (data && sscanf((const char *)data, "%u/%u/%u", &start, &cur, &end) == 3) {
            set_elapsed(p, (double)(uint32_t)(cur - start) / META_RTP_RATE);
            p->now.duration = (double)(uint32_t)(end - start) / META_RTP_RATE;
            clock_update(p);
        }
        break;
#if SP_UI_PLIST
    case COPL:
        if (data)
            handle_copl(p, data, n);
        break;
#endif
    case CLIP:
        if (data) {
            set_text(p->clip, sizeof(p->clip), data, n);
            dacp_log(p, 1, "clip", p->clip);
        }
        break;
    case ACRE:
        if (data) {
            set_text(p->acre, sizeof(p->acre), data, n);
            dacp_log(p, 2, "acre", p->acre);
        }
        break;
    case DAID:
        if (data) {
            char id[32];
            set_text(id, sizeof(id), data, n);
            dacp_log(p, 8, "daid", id);
        }
        break;
    case DAPO:
        // The source's DACP port from its mDNS record, 0 when it went away
        p->dapo = data ? (unsigned)strtoul((const char *)data, NULL, 10) : 0;
        if (p->dapo > 65535)
            p->dapo = 0;
        if (p->dapo) {
            char port[8];
            snprintf(port, sizeof(port), "%u", p->dapo);
            dacp_log(p, 4, "dapo", port);
        }
        break;
    default:
        break;
    }
}

static void handle_core(struct pipe *p, uint32_t code, const uint8_t *data, size_t n)
{
    if (code == MINM || code == ASAR)
        p->session = true;
    switch (code) {
    case MINM:
        set_text(p->now.title, sizeof(p->now.title), data, n);
        break;
    case ASAR:
        set_text(p->now.artist, sizeof(p->now.artist), data, n);
        break;
    case ASTM:
        // Track length in ms, network order
        if (n == 4)
            p->now.duration = (double)((uint32_t)data[0] << 24 | (uint32_t)data[1] << 16 |
                                       (uint32_t)data[2] << 8 | data[3]) / 1000.0;
        break;
    default:
        break;
    }
}

// One complete "<item>...</item>" in item (NUL terminated)
static void handle_item(struct pipe *p, const char *item)
{
    static const char tag[] = "<data encoding=\"base64\">";
    unsigned type, code, length;
    const char *it = strstr(item, "<item>");
    const char *d, *e, *next;
    uint8_t *data = NULL;
    size_t n = 0;

    // An item cut off by a writer that stopped runs into the next one: that one counts
    while (it && (next = strstr(it + 1, "<item>")))
        it = next;
    if (!it || sscanf(it, "<item><type>%x</type><code>%x</code><length>%u</length>", &type, &code,
                      &length) != 3)
        return;
    if (type != SSNC && type != CORE)
        return;
    d = length ? strstr(it, tag) : NULL;
    e = d ? strstr(d, "</data>") : NULL;
    if (e) {
        d += strlen(tag);
        data = b64_decode(d, (size_t)(e - d), &n);
    }
    if (type == SSNC)
        handle_ssnc(p, code, data, n);
    else if (data)
        handle_core(p, code, data, n);
    free(data);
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

// True when the writer is gone: the instance stopped or restarted
static bool drain(struct pipe *p)
{
    for (;;) {
        ssize_t r;

        if (p->cap - p->len < META_READ_CHUNK + 1) {
            size_t cap = p->cap ? p->cap * 2 : META_READ_CHUNK * 2;
            char *b = realloc(p->buf, cap);

            if (!b)
                return false;
            p->buf = b;
            p->cap = cap;
        }
        r = read(p->fd, p->buf + p->len, META_READ_CHUNK);
        // EAGAIN: nothing more now. 0: no writer at the moment.
        if (r <= 0)
            return r == 0;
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

// The sender's connection gone for META_GONE_MS ends its session. Only once it was
// counted, so a host where counting fails keeps its sessions.
static void clients_track(struct pipe *p, int clients)
{
    unsigned long t = now_ms();

    if (!p->session)
        return;
    if (clients > 0) {
        p->had_client = true;
        p->gone_at = 0;
        return;
    }
    if (!p->had_client)
        return;
    if (!p->gone_at)
        p->gone_at = t ? t : 1;
    else if (t - p->gone_at >= META_GONE_MS) {
        session_end(p, "sender gone", true);
        p->sender[0] = '\0';
    }
}

void meta_poll(const struct airplay_dev *devs, int n)
{
    for (int i = 0; i < AIRPLAY_DEV_MAX; i++)
        pipes[i].seen = false;
    for (int i = 0; i < n; i++) {
        struct pipe *p;

        if (!(p = slot(devs[i].id)))
            continue;
        p->seen = true;
        if (p->fd < 0)
            pipe_open(p);
        if (p->fd >= 0 && drain(p)) {
            if (p->session)
                session_end(p, "instance stopped", true);
            p->sender[0] = '\0';
        }
        clients_track(p, devs[i].clients);
        // DACP of a classic sender, else the AirPlay 2 command FIFO: an AirPlay 2 sender sends no DACP
        if (dacp_complete(p)) {
            p->now.remote = true;
            dacp_log(p, 16, "remote", "dacp");
        } else if (p->session && ctl_ready(p)) {
            p->now.remote = true;
            dacp_log(p, 32, "remote", "ap2");
        } else {
            p->now.remote = false;
        }
    }
    for (int i = 0; i < AIRPLAY_DEV_MAX; i++)
        if (pipes[i].used && !pipes[i].seen)
            pipe_close(&pipes[i]);
}

// Playing, or stopped so recently that more may follow
static bool active(struct pipe *p)
{
    if (p->lingering && now_ms() - p->stopped_at > META_STOP_GRACE_MS)
        p->lingering = false;
    return p->playing || p->lingering;
}

// Has a cover to show now
static bool showable(struct pipe *p)
{
    return p->used && p->session && active(p) && p->cover_len;
}

const uint8_t *meta_cover(size_t *len, unsigned *out_serial)
{
    const struct pipe *best;

    // The selected device until its session ends or it stops. A pick made without a cover
    // lasts as long as the session, its cover then follows the normal rules.
    if (selected && selected_bare && selected->cover_len)
        selected_bare = false;
    if (selected && !(selected_bare ? selected->used && selected->session : showable((struct pipe *)selected)))
        selected = NULL;
    best = selected;
    // Else the device that started playing first wins, until it stops
    for (int i = 0; i < AIRPLAY_DEV_MAX && !selected; i++) {
        struct pipe *p = &pipes[i];

        if (showable(p) && (!best || p->started < best->started))
            best = p;
    }
    if (best != shown || (best && best->cover_serial != shown_cover_serial)) {
        shown = best;
        shown_cover_serial = best ? best->cover_serial : 0;
        serial++;
        if (best)
            snprintf(last_id, sizeof(last_id), "%s", best->id);
    }
    *out_serial = serial;
    *len = best ? best->cover_len : 0;
    return best ? best->cover : NULL;
}

const char *meta_last_device(void)
{
    return last_id;
}

const struct meta_now *meta_now(void)
{
    return shown && shown->session ? &shown->now : NULL;
}

static struct pipe *find(const char *id)
{
    for (int i = 0; i < AIRPLAY_DEV_MAX; i++)
        if (pipes[i].used && !strcmp(pipes[i].id, id))
            return &pipes[i];
    return NULL;
}

const struct meta_now *meta_device(const char *id)
{
    struct pipe *p = find(id);

    return p && p->session ? &p->now : NULL;
}

bool meta_select(const char *id)
{
    struct pipe *p = find(id);

    if (!p || !showable(p))
        return false;
    selected = p;
    selected_bare = false;
    return true;
}

bool meta_pick(const char *id)
{
    struct pipe *p = find(id);

    if (!p || !p->session)
        return false;
    selected = p;
    selected_bare = !showable(p);
    return true;
}

static bool has(const char *s, const char *what)
{
    return strstr(s, what) != NULL;
}

enum meta_host meta_host_kind(const struct meta_now *n)
{
    // AirPlay 2 model ids, MacBookPro18,3, Macmini9,1 and Mac14,2 all start with Mac
    static const struct {
        const char *key;
        enum meta_host kind;
    } models[] = {
        { "iPhone", META_HOST_IPHONE },        { "iPad", META_HOST_IPAD },   { "iPod", META_HOST_IPOD },
        { "Mac", META_HOST_MAC },              { "iMac", META_HOST_MAC },    { "AppleTV", META_HOST_APPLE_TV },
        { "AudioAccessory", META_HOST_HOMEPOD },
    }, agents[] = {
        { "Macintosh", META_HOST_MAC }, { "Windows", META_HOST_PC },
        { "iPhone", META_HOST_IPHONE }, { "iPad", META_HOST_IPAD },
    }, names[] = {
        { "iPhone", META_HOST_IPHONE }, { "iPad", META_HOST_IPAD },    { "iPod", META_HOST_IPOD },
        { "MacBook", META_HOST_MAC },   { "iMac", META_HOST_MAC },     { "Mac mini", META_HOST_MAC },
        { "Mac Pro", META_HOST_MAC },   { "Mac Studio", META_HOST_MAC }, { "Apple TV", META_HOST_APPLE_TV },
        { "HomePod", META_HOST_HOMEPOD },
    };

    if (!n)
        return META_HOST_AIRPLAY;
    for (size_t i = 0; i < sizeof(models) / sizeof(models[0]); i++)
        if (!strncmp(n->host_model, models[i].key, strlen(models[i].key)))
            return models[i].kind;
    for (size_t i = 0; i < sizeof(agents) / sizeof(agents[0]); i++)
        if (has(n->host_agent, agents[i].key))
            return agents[i].kind;
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if (has(n->host_name, names[i].key))
            return names[i].kind;
    return META_HOST_AIRPLAY;
}

const char *meta_host_type(enum meta_host k)
{
    switch (k) {
    case META_HOST_IPHONE:
        return "iPhone";
    case META_HOST_IPAD:
        return "iPad";
    case META_HOST_IPOD:
        return "iPod";
    case META_HOST_MAC:
        return "Mac";
    case META_HOST_PC:
        return "PC";
    case META_HOST_APPLE_TV:
        return "Apple TV";
    case META_HOST_HOMEPOD:
        return "HomePod";
    default:
        return "AirPlay";
    }
}

const char *meta_host_label(const struct meta_now *n)
{
    enum meta_host kind = meta_host_kind(n);

    // The sender's own name, else its kind ("Mac" reads better than "MacBookPro18,3"),
    // else the model of a kind not known here
    if (n && n->host_name[0])
        return n->host_name;
    if (kind != META_HOST_AIRPLAY)
        return meta_host_type(kind);
    if (n && n->host_model[0])
        return n->host_model;
    return meta_host_type(META_HOST_AIRPLAY);
}

double meta_position(const struct meta_now *now)
{
    if (!now)
        return 0;
    // meta_now() hands out the struct inside its pipe
    return position((const struct pipe *)((const char *)now - offsetof(struct pipe, now)), now_ms());
}

static bool remote(const struct pipe *p, const char *cmd)
{
    if (!p || !p->now.remote)
        return false;
    if (dacp_complete(p))
        return dacp_send(p->clip, p->dapo, p->acre, cmd);
    // Only the plain command words, one line is atomic in the FIFO
    char line[32];
    size_t n = strlen(cmd);
    if (!n || n >= sizeof(line) - 1)
        return false;
    for (size_t i = 0; i < n; i++)
        if (cmd[i] < 'a' || cmd[i] > 'z')
            return false;
    int fd = ctl_open(p);
    if (fd < 0)
        return false;
    snprintf(line, sizeof(line), "%s\n", cmd);
    ssize_t w = write(fd, line, n + 1);
    close(fd);
    return w == (ssize_t)(n + 1);
}

bool meta_remote(const char *cmd)
{
    return remote(shown, cmd);
}

bool meta_remote_device(const char *id, const char *cmd)
{
    const struct pipe *p = find(id);

    return p && p->session && remote(p, cmd);
}

unsigned meta_activity(void)
{
    return activity;
}

unsigned meta_pin_asked(const char **id)
{
    *id = pin_id;
    return pin_asked;
}

const char *meta_sender(const char *id)
{
    for (int i = 0; i < AIRPLAY_DEV_MAX; i++)
        if (pipes[i].used && !strcmp(pipes[i].id, id))
            return pipes[i].sender;
    return "";
}
