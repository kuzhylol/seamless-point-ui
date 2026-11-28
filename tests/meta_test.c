// Host test of meta.c on real FIFOs in a temp dir (SP_META_DIR), fed with items in
// shairport-sync's pipe format: sessions, the sender, the cover and meta_select().
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "dacp.h"
#include "meta.h"

#define CHECK(c)                                                                  \
    do {                                                                          \
        if (!(c)) {                                                               \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); \
            return 1;                                                             \
        }                                                                         \
    } while (0)
#define NDEV 3

static char dir[64];
static struct airplay_dev devs[NDEV] = { { .id = "usb" }, { .id = "bt1" }, { .id = "dac" } };
static int wfd[NDEV] = { -1, -1, -1 };

static int dacp_sent;
bool dacp_send(const char *ip, unsigned port, const char *active_remote, const char *cmd)
{
    (void)ip;
    (void)port;
    (void)active_remote;
    (void)cmd;
    dacp_sent++;
    return true;
}

static void poll_all(void)
{
    meta_poll(devs, NDEV);
}

static void b64(const uint8_t *in, size_t n, char *out)
{
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;

    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16 | (i + 1 < n ? (uint32_t)in[i + 1] << 8 : 0) |
                     (i + 2 < n ? in[i + 2] : 0);

        out[o++] = t[v >> 18 & 63];
        out[o++] = t[v >> 12 & 63];
        out[o++] = i + 1 < n ? t[v >> 6 & 63] : '=';
        out[o++] = i + 2 < n ? t[v & 63] : '=';
    }
    out[o] = '\0';
}

// The writer end, as shairport-sync opens it: once, kept open
static int writer(int d)
{
    char path[128];

    if (wfd[d] >= 0)
        return wfd[d];
    snprintf(path, sizeof(path), "%s/%s", dir, devs[d].id);
    wfd[d] = open(path, O_WRONLY | O_NONBLOCK);
    if (wfd[d] < 0)
        fprintf(stderr, "open %s: %s\n", path, strerror(errno));
    return wfd[d];
}

static void writer_close(int d)
{
    close(wfd[d]);
    wfd[d] = -1;
}

static uint32_t fourcc(const char *c)
{
    return (uint32_t)(uint8_t)c[0] << 24 | (uint32_t)(uint8_t)c[1] << 16 | (uint32_t)(uint8_t)c[2] << 8 |
           (uint8_t)c[3];
}

// One item, then a poll so it is parsed
static void send_item(int d, const char *type, const char *code, const char *text)
{
    char buf[1024], enc[512];
    size_t n = text ? strlen(text) : 0;
    int fd = writer(d);
    int len;

    if (n) {
        b64((const uint8_t *)text, n, enc);
        len = snprintf(buf, sizeof(buf),
                       "<item><type>%x</type><code>%x</code><length>%zu</length>\n<data encoding=\"base64\">\n%s</data>"
                       "</item>\n",
                       fourcc(type), fourcc(code), n, enc);
    } else {
        len = snprintf(buf, sizeof(buf), "<item><type>%x</type><code>%x</code><length>0</length></item>\n",
                       fourcc(type), fourcc(code));
    }
    if (fd < 0 || write(fd, buf, (size_t)len) != len)
        fprintf(stderr, "write to %s failed\n", devs[d].id);
    poll_all();
}

static void write_raw(int d, const char *text)
{
    int fd = writer(d);
    size_t n = strlen(text);
    if (fd < 0 || write(fd, text, n) != (ssize_t)n)
        fprintf(stderr, "write to %s failed\n", devs[d].id);
    poll_all();
}
static void ssnc(int d, const char *code, const char *text)
{
    send_item(d, "ssnc", code, text);
}

static const char *cover(size_t *len)
{
    unsigned serial;
    static size_t dummy;

    return (const char *)meta_cover(len ? len : &dummy, &serial);
}

static bool cover_is(const char *want)
{
    size_t len;
    const char *c = cover(&len);

    return c && len == strlen(want) && !memcmp(c, want, len);
}

// A sender connects and starts playing with this cover
static void session(int d, const char *ip, const char *model, const char *name, const char *pict)
{
    ssnc(d, "conn", ip);
    ssnc(d, "clip", ip);
    if (model)
        ssnc(d, "cmod", model);
    if (name)
        ssnc(d, "snam", name);
    ssnc(d, "pbeg", NULL);
    if (pict)
        ssnc(d, "PICT", pict);
}

static void wait_ms(int ms)
{
    for (int t = 0; t < ms; t += 50) {
        usleep(50 * 1000);
        poll_all();
    }
}

static enum meta_host kind(const char *model, const char *agent, const char *name)
{
    struct meta_now n;

    memset(&n, 0, sizeof(n));
    snprintf(n.host_model, sizeof(n.host_model), "%s", model);
    snprintf(n.host_agent, sizeof(n.host_agent), "%s", agent);
    snprintf(n.host_name, sizeof(n.host_name), "%s", name);
    return meta_host_kind(&n);
}

// AirPlay 2 next track: a new conn from the same sender, no new name. The cover and the
// name stay until the new artwork replaces them.
static int ap2_next_track(void)
{
    const char *name = "Oleh\xe2\x80\x99s iPhone";
    const struct meta_now *n;
    size_t len;
    unsigned s1, s2;
    ssnc(0, "disc", NULL);
    ssnc(1, "disc", NULL);
    ssnc(2, "disc", NULL);
    session(0, "10.0.0.5", "iPhone14,2", name, "COVER1");
    ssnc(0, "clip", "10.0.0.5");
    CHECK(cover_is("COVER1"));
    CHECK(!strcmp(meta_sender("usb"), name));
    meta_cover(&len, &s1);
    ssnc(0, "pend", NULL);
    CHECK(cover_is("COVER1"));
    ssnc(0, "conn", "10.0.0.5");
    ssnc(0, "clip", "10.0.0.5");
    ssnc(0, "pbeg", NULL);
    CHECK(meta_cover(&len, &s2) && s2 == s1);
    CHECK(cover_is("COVER1"));
    n = meta_device("usb");
    CHECK(n && !strcmp(n->host_name, name));
    CHECK(!strcmp(meta_sender("usb"), name));
    ssnc(0, "PICT", "COVER2");
    CHECK(cover_is("COVER2"));
    CHECK(meta_device("usb"));
    // aend then conn: the cover stays while the sender plays on
    ssnc(0, "aend", NULL);
    ssnc(0, "conn", "10.0.0.5");
    ssnc(0, "pbeg", NULL);
    CHECK(cover_is("COVER2"));
    CHECK(!strcmp(meta_sender("usb"), name));
    // A different sender replaces it: cover and name go, its own name wins
    ssnc(0, "conn", "10.0.0.9");
    CHECK(!cover(NULL));
    CHECK(!meta_sender("usb")[0]);
    ssnc(0, "snam", "Other");
    CHECK(!strcmp(meta_sender("usb"), "Other"));
    // The sender leaves
    ssnc(0, "clip", "10.0.0.9");
    ssnc(0, "disc", "10.0.0.9");
    CHECK(!meta_sender("usb")[0]);
    return 0;
}
static int test(void)
{
    const struct meta_now *n;

    // The FIFOs are made and opened on the first poll
    poll_all();
    CHECK(writer(0) >= 0 && writer(1) >= 0 && writer(2) >= 0);
    CHECK(!cover(NULL));
    CHECK(!meta_device("usb"));

    // a. The handshake names the sender, then the cover arrives
    session(0, "192.168.1.20", "iPhone14,2", "Oleh's iPhone", "COVER-A");
    n = meta_device("usb");
    CHECK(n && !strcmp(n->host_model, "iPhone14,2") && !strcmp(n->host_name, "Oleh's iPhone"));
    CHECK(meta_host_kind(n) == META_HOST_IPHONE);
    CHECK(!strcmp(meta_host_label(n), "Oleh's iPhone"));
    CHECK(cover_is("COVER-A"));
    CHECK(meta_now() == n);
    send_item(0, "core", "minm", "Song");
    CHECK(!strcmp(meta_now()->title, "Song"));

    // b. Between two tracks of the same sender the cover stays
    ssnc(0, "pend", NULL);
    CHECK(cover_is("COVER-A"));
    ssnc(0, "pbeg", NULL);
    CHECK(cover_is("COVER-A"));
    CHECK(meta_device("usb"));

    // c. The AirPlay 2 sender disconnects: cover, text and sender go
    ssnc(0, "disc", "192.168.1.20");
    CHECK(!cover(NULL));
    CHECK(!meta_device("usb"));
    CHECK(!meta_now());

    // d. A new session shows no old cover before its own PICT
    session(0, "192.168.1.21", "MacBookPro18,3", NULL, NULL);
    CHECK(!cover(NULL));
    n = meta_device("usb");
    CHECK(n && n->title[0] == '\0' && meta_host_kind(n) == META_HOST_MAC);
    CHECK(!strcmp(meta_host_label(n), "Mac"));
    ssnc(0, "PICT", "COVER-B");
    CHECK(cover_is("COVER-B"));
    // A late disc of the replaced sender ends nothing
    ssnc(0, "disc", "192.168.1.20");
    CHECK(cover_is("COVER-B"));

    // e. aend while paused keeps the cover, aend after a stop ends the session
    ssnc(0, "paus", NULL);
    ssnc(0, "aend", NULL);
    CHECK(cover_is("COVER-B"));
    ssnc(0, "pend", NULL);
    ssnc(0, "aend", NULL);
    CHECK(!cover(NULL));
    CHECK(!meta_device("usb"));

    // f. The instance stops: its writer closes
    session(0, "192.168.1.22", NULL, "Kitchen iPad", "COVER-C");
    CHECK(cover_is("COVER-C"));
    // A sender has to ask for the device's password
    {
        const char *id;
        unsigned before = meta_pin_asked(&id);

        ssnc(0, "pinr", NULL);
        CHECK(meta_pin_asked(&id) == before + 1 && !strcmp(id, "usb"));
        CHECK(cover_is("COVER-C"));
    }
    // A cover cut off by a writer that stopped, then the next writer's cover
    write_raw(0, "<item><type>73736e63</type><code>50494354</code><length>9000</length>\n"
                 "<data encoding=\"base64\">\n/9j/4AAQSkZJRgABAQ");
    ssnc(0, "PICT", "COVER-C2");
    CHECK(cover_is("COVER-C2"));
    CHECK(meta_host_kind(meta_device("usb")) == META_HOST_IPAD);
    writer_close(0);
    poll_all();
    CHECK(!cover(NULL));
    CHECK(!meta_device("usb"));

    // g. The sender's connection gone for 3 s ends the session, a short gap doesn't
    session(0, "192.168.1.23", NULL, NULL, "COVER-D");
    devs[0].clients = 1;
    poll_all();
    devs[0].clients = 0;
    wait_ms(1000);
    devs[0].clients = 1;
    poll_all();
    devs[0].clients = 0;
    wait_ms(2000);
    CHECK(cover_is("COVER-D"));
    wait_ms(1200);
    CHECK(!cover(NULL));
    CHECK(!meta_device("usb"));

    // h. Two devices play: the first one shows, meta_select() picks another until it ends
    session(0, "192.168.1.24", "iPhone15,3", "Phone", "COVER-U");
    usleep(20 * 1000);
    session(1, "192.168.1.30", "iPad13,4", "Tablet", "COVER-T");
    CHECK(cover_is("COVER-U"));
    CHECK(!strcmp(meta_last_device(), "usb"));
    CHECK(meta_select("bt1"));
    CHECK(cover_is("COVER-T"));
    CHECK(!strcmp(meta_last_device(), "bt1"));
    CHECK(meta_now() && !strcmp(meta_now()->host_name, "Tablet"));
    // A device without a cover, or none at all, can't be picked
    session(2, "192.168.1.40", NULL, NULL, NULL);
    CHECK(!meta_select("dac"));
    CHECK(!meta_select("nope"));
    CHECK(cover_is("COVER-T"));
    // The picked one stays while the first keeps playing, until its session ends
    ssnc(0, "PICT", "COVER-U2");
    CHECK(cover_is("COVER-T"));
    ssnc(1, "disc", "192.168.1.30");
    CHECK(cover_is("COVER-U2"));
    CHECK(!strcmp(meta_last_device(), "usb"));
    // meta_pick() also takes a session without a cover: no bytes, its now playing, then its art
    CHECK(!meta_pick("nope"));
    CHECK(meta_pick("dac"));
    CHECK(!cover(NULL));
    CHECK(meta_now() && meta_now() == meta_device("dac"));
    CHECK(!strcmp(meta_last_device(), "dac"));
    ssnc(2, "PICT", "COVER-D");
    CHECK(cover_is("COVER-D"));
    ssnc(2, "disc", "192.168.1.40");
    CHECK(cover_is("COVER-U2"));

    // i. Sender kinds from the model, the user agent and the name
    CHECK(kind("AppleTV11,1", "", "") == META_HOST_APPLE_TV);
    CHECK(kind("AudioAccessory5,1", "", "") == META_HOST_HOMEPOD);
    CHECK(kind("MacBookPro18,3", "", "") == META_HOST_MAC);
    CHECK(kind("Macmini9,1", "", "") == META_HOST_MAC);
    CHECK(kind("iMac21,1", "", "") == META_HOST_MAC);
    CHECK(kind("iPad13,4", "", "") == META_HOST_IPAD);
    CHECK(kind("iPod9,1", "", "") == META_HOST_IPOD);
    CHECK(kind("", "iTunes/12.12 (Macintosh; OS X 13.0)", "") == META_HOST_MAC);
    CHECK(kind("", "iTunes/12.10 (Windows; Microsoft Windows 10)", "") == META_HOST_PC);
    CHECK(kind("", "AirPlay/620.8.2", "Kitchen iPad") == META_HOST_IPAD);
    CHECK(kind("", "", "Oleh's MacBook Air") == META_HOST_MAC);
    CHECK(kind("", "", "Living Room") == META_HOST_AIRPLAY);
    CHECK(kind("", "", "") == META_HOST_AIRPLAY);
    CHECK(!strcmp(meta_host_label(NULL), "AirPlay"));
    CHECK(!strcmp(meta_host_type(META_HOST_APPLE_TV), "Apple TV"));
    // j. The real 5.6.2 order of an AirPlay 2 session, dapo comes later from the avahi thread
    ssnc(0, "acre", "123456");
    ssnc(0, "daid", "ABCDEF");
    ssnc(0, "conn", "192.168.1.40");
    ssnc(0, "clip", "192.168.1.40");
    ssnc(0, "acre", "123456");
    ssnc(0, "snam", "Phone");
    ssnc(0, "cmod", "iPhone14,2");
    ssnc(0, "pbeg", NULL);
    ssnc(0, "PICT", "COVER-R");
    n = meta_device("usb");
    CHECK(n && !n->remote);
    ssnc(0, "dapo", "49152");
    n = meta_device("usb");
    CHECK(n && n->remote);
    // A track change, a pause and the aend 5 s after it keep it
    ssnc(0, "pend", NULL);
    ssnc(0, "pbeg", NULL);
    CHECK(meta_device("usb") && meta_device("usb")->remote);
    ssnc(0, "paus", NULL);
    ssnc(0, "aend", NULL);
    n = meta_device("usb");
    CHECK(n && n->remote);
    // The service withdrawn and back
    ssnc(0, "dapo", "0");
    CHECK(meta_device("usb") && !meta_device("usb")->remote);
    ssnc(0, "dapo", "49152");
    CHECK(meta_device("usb") && meta_device("usb")->remote);
    ssnc(0, "pend", NULL);
    ssnc(0, "aend", NULL);
    CHECK(!meta_device("usb"));
    // k. Classic AirPlay: clip, acre and daid from ANNOUNCE, dapo before the cover
    ssnc(0, "conn", "192.168.1.41");
    ssnc(0, "clip", "192.168.1.41");
    ssnc(0, "acre", "654321");
    ssnc(0, "daid", "FEDCBA");
    ssnc(0, "pbeg", NULL);
    ssnc(0, "dapo", "50000");
    ssnc(0, "PICT", "COVER-S");
    n = meta_device("usb");
    CHECK(n && n->remote);
    ssnc(0, "pend", NULL);
    ssnc(0, "pbeg", NULL);
    CHECK(meta_device("usb") && meta_device("usb")->remote);
    ssnc(0, "disc", "192.168.1.41");
    CHECK(!meta_device("usb"));
    // l. AirPlay 2 sender with no DACP (the iPhone case): the command FIFO of shairport-sync-v2
    char ctl[128];
    char buf[64];
    int rfd;
    snprintf(ctl, sizeof(ctl), "%s/usb.remote", dir);
    ssnc(0, "conn", "2001:db8::46f6");
    ssnc(0, "clip", "2001:db8::46f6");
    ssnc(0, "snam", "Phone");
    ssnc(0, "cmod", "iPhone14,2");
    ssnc(0, "pbeg", NULL);
    ssnc(0, "PICT", "COVER-T");
    // no FIFO: greyed, and a tap goes nowhere
    n = meta_device("usb");
    CHECK(n && !n->remote);
    CHECK(meta_select("usb"));
    CHECK(!meta_remote("nextitem"));
    // FIFO without a reader (v1, or the instance is not running): still greyed, nothing blocks
    CHECK(mkfifo(ctl, 0600) == 0);
    poll_all();
    n = meta_device("usb");
    CHECK(n && !n->remote);
    CHECK(!meta_remote("nextitem"));
    // shairport-sync-v2 reads it: enabled, commands arrive as lines
    rfd = open(ctl, O_RDONLY | O_NONBLOCK);
    CHECK(rfd >= 0);
    poll_all();
    n = meta_device("usb");
    CHECK(n && n->remote);
    dacp_sent = 0;
    CHECK(meta_remote("nextitem"));
    CHECK(meta_remote("playpause"));
    memset(buf, 0, sizeof(buf));
    CHECK(read(rfd, buf, sizeof(buf) - 1) == (ssize_t)strlen("nextitem\nplaypause\n"));
    CHECK(!strcmp(buf, "nextitem\nplaypause\n"));
    CHECK(dacp_sent == 0);
    // only plain command words
    CHECK(!meta_remote(""));
    CHECK(!meta_remote("a b"));
    CHECK(!meta_remote("next\nitem"));
    CHECK(read(rfd, buf, sizeof(buf)) <= 0); // nothing more written
    ssnc(0, "disc", "2001:db8::46f6");
    CHECK(!meta_device("usb"));
    // a classic sender with complete DACP on the same instance goes over DACP, not the FIFO
    ssnc(0, "conn", "192.168.1.42");
    ssnc(0, "clip", "192.168.1.42");
    ssnc(0, "acre", "111");
    ssnc(0, "daid", "AAA");
    ssnc(0, "pbeg", NULL);
    ssnc(0, "dapo", "50001");
    ssnc(0, "PICT", "COVER-U");
    n = meta_device("usb");
    CHECK(n && n->remote);
    CHECK(meta_select("usb"));
    CHECK(meta_remote("previtem"));
    CHECK(dacp_sent == 1);
    CHECK(read(rfd, buf, sizeof(buf)) <= 0); // nothing more written
    ssnc(0, "disc", "192.168.1.42");
    close(rfd);
    unlink(ctl);
    return ap2_next_track();
}

int main(void)
{
    int rc;

    snprintf(dir, sizeof(dir), "/tmp/sp-meta-test.XXXXXX");
    if (!mkdtemp(dir))
        return 2;
    setenv("SP_META_DIR", dir, 1);
    rc = test();
    for (int d = 0; d < NDEV; d++) {
        char path[128];

        if (wfd[d] >= 0)
            close(wfd[d]);
        snprintf(path, sizeof(path), "%s/%s", dir, devs[d].id);
        unlink(path);
    }
    // The pipes go with the devices
    meta_poll(devs, 0);
    rmdir(dir);
    printf("meta: %s\n", rc ? "FAIL" : "PASS");
    return rc;
}
