// Platform modules the UI calls, without shairport-sync, ALSA, BlueZ or the touch device
#include "stubs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "airplay.h"
#include "bt.h"
#include "bt_ui.h"
#include "cover.h"
#include "font.h"
#include "gesture.h"
#include "keys.h"
#include "pin.h"
#include "meta.h"
#include "net.h"
#include "volume.h"

int stub_switches;
bool stub_cover_on;
bool stub_session;
unsigned stub_cover_serial;
bool stub_gesture;
bool stub_bt_working;
int stub_selects;
char stub_selected[32];
int stub_ndevs = 2;
bool stub_bt_v1;
bool stub_follow;
bool stub_bt_only;
int stub_bt_rows;
bool stub_bt_ready = true;
int stub_bt_found;
int stub_bt_battery = -1;
int stub_bt_lists;
bool stub_bt_awake;
bool stub_bt_scanning;
int stub_vol = -1;
bool stub_remote;
int stub_remotes;
char stub_remote_cmd[16];
int stub_dev_remotes;
char stub_remote_dev[32];
unsigned stub_meta_activity;
char stub_host[64];
unsigned stub_pin_asked;
char stub_pin_asked_dev[32];
char stub_pins[2][8];
int stub_pin_news;
int stub_vol_set = -1;
bool stub_net_link = true;
char stub_net_ip[16];
char stub_vol_dev[32];
int stub_clients;
char stub_sender[64];
char stub_last_dev[32];
static bool set_v1[2];
static bool was_set[2];

static const uint8_t cover_bytes[16];
bool stub_timed;
double stub_pos;
static struct meta_now now = { .title = "Title", .artist = "Artist" };

const char *airplay_get(const char *dev)
{
    bool bt = dev && !strcmp(dev, "bt1");

    if (stub_follow && dev && was_set[bt])
        return set_v1[bt] ? "v1" : "v2";
    return bt && stub_bt_v1 ? "v1" : "v2";
}

int airplay_set(const char *dev, const char *version)
{
    if (stub_follow && dev) {
        was_set[!strcmp(dev, "bt1")] = true;
        set_v1[!strcmp(dev, "bt1")] = !strcmp(version, "v1");
    }
    stub_switches++;
    return 0;
}

const char *airplay_busy(void)
{
    return NULL;
}

int airplay_devices(struct airplay_dev *out, int max)
{
    static const char *ids[] = { "usb", "bt1" };
    int n = max < stub_ndevs ? max : stub_ndevs;

    for (int i = 0; i < n; i++) {
        memset(&out[i], 0, sizeof(out[i]));
        int k = stub_bt_only ? 1 : i;

        strcpy(out[i].id, ids[k]);
        strcpy(out[i].name, ids[k]);
        out[i].bt = k > 0;
        out[i].clients = k == 0 ? stub_clients : 0;
    }
    return n;
}

int volume_get(const struct airplay_dev *d)
{
    (void)d;
    return stub_vol;
}

int volume_set(const struct airplay_dev *d, int pct)
{
    snprintf(stub_vol_dev, sizeof(stub_vol_dev), "%s", d->id);
    stub_vol_set = pct;
    return 0;
}

void volume_close_all(void)
{
}

void meta_poll(const struct airplay_dev *devs, int n)
{
    (void)devs;
    (void)n;
}

const uint8_t *meta_cover(size_t *len, unsigned *serial)
{
    *len = sizeof(cover_bytes);
    *serial = stub_cover_serial;
    return stub_cover_on ? cover_bytes : NULL;
}

const char *meta_last_device(void)
{
    return stub_last_dev;
}
const char *meta_sender(const char *id)
{
    (void)id;
    return stub_sender;
}

const struct meta_now *meta_now(void)
{
    now.remote = stub_remote;
    now.has_elapsed = stub_timed;
    now.duration = stub_timed ? 200 : 0;
    return stub_cover_on || stub_session ? &now : NULL;
}

const struct meta_now *meta_device(const char *id)
{
    (void)id;
    return NULL;
}

bool meta_select(const char *id)
{
    stub_selects++;
    snprintf(stub_selected, sizeof(stub_selected), "%s", id);
    return stub_cover_on;
}

bool meta_pick(const char *id)
{
    stub_selects++;
    snprintf(stub_selected, sizeof(stub_selected), "%s", id);
    return stub_cover_on || stub_session;
}

enum meta_host meta_host_kind(const struct meta_now *n)
{
    (void)n;
    return META_HOST_AIRPLAY;
}

const char *meta_host_type(enum meta_host k)
{
    (void)k;
    return "AirPlay";
}

const char *meta_host_label(const struct meta_now *n)
{
    (void)n;
    return stub_host;
}

double meta_position(const struct meta_now *n)
{
    (void)n;
    return stub_pos;
}

bool meta_remote(const char *cmd)
{
    stub_remotes++;
    snprintf(stub_remote_cmd, sizeof(stub_remote_cmd), "%s", cmd);
    return true;
}

// An 8x8 black RGB565 cover, freed by home.c
uint8_t *cover_decode(const uint8_t *data, size_t len, int box, int *w, int *h)
{
    (void)data;
    (void)len;
    (void)box;
    *w = 8;
    *h = 8;
    return calloc(8 * 8, 2);
}

bool net_ipv4(const char *ifname, char *out, size_t n)
{
    (void)ifname;
    snprintf(out, n, "%s", stub_net_ip);
    return out[0] != '\0';
}
bool net_link(const char *ifname)
{
    (void)ifname;
    return stub_net_link;
}

const lv_font_t *font_text(void)
{
    return LV_FONT_DEFAULT;
}

const lv_font_t *font_small(void)
{
    return LV_FONT_DEFAULT;
}
const lv_font_t *font_body(void)
{
    return LV_FONT_DEFAULT;
}
void keys_poll(keys_cb cb)
{
    (void)cb;
}
bool meta_remote_device(const char *id, const char *cmd)
{
    stub_dev_remotes++;
    snprintf(stub_remote_dev, sizeof(stub_remote_dev), "%s", id);
    snprintf(stub_remote_cmd, sizeof(stub_remote_cmd), "%s", cmd);
    return stub_remote;
}
unsigned meta_activity(void)
{
    return stub_meta_activity;
}
unsigned meta_pin_asked(const char **id)
{
    *id = stub_pin_asked_dev;
    return stub_pin_asked;
}
// The codes of "usb" and "bt1"
static char *stub_pin_of(const char *dev)
{
    return !strcmp(dev, "usb") ? stub_pins[0] : !strcmp(dev, "bt1") ? stub_pins[1] : NULL;
}
bool pin_get(const char *dev, char *out, size_t size)
{
    char *p = stub_pin_of(dev);

    snprintf(out, size, "%s", p ? p : "");
    return p && *p;
}
int pin_new(const char *dev, char *out)
{
    char *p = stub_pin_of(dev);

    if (!p)
        return -1;
    stub_pin_news++;
    snprintf(out, PIN_LEN + 1, "%04d", (1234 + 1111 * stub_pin_news) % 10000);
    snprintf(p, PIN_LEN + 1, "%s", out);
    return 0;
}
int pin_clear(const char *dev)
{
    char *p = stub_pin_of(dev);

    if (!p)
        return -1;
    p[0] = '\0';
    return 0;
}
bool pin_busy(void)
{
    return false;
}

void gesture_open(const char *path)
{
    (void)path;
}

bool gesture_long_press(void)
{
    bool g = stub_gesture;

    stub_gesture = false;
    return g;
}

#ifdef SP_TEST_REAL_BT_UI
// bt_ui.c itself runs, the bt-device-ctl layer under it is faked
int bt_paired(struct bt_dev *out, int max)
{
    int n = max < stub_bt_rows ? max : stub_bt_rows;

    for (int i = 0; i < n; i++) {
        snprintf(out[i].mac, sizeof(out[i].mac), "00:00:00:00:00:0%c", (char)('0' + i % 10));
        snprintf(out[i].name, sizeof(out[i].name), "Speaker %d", i);
        out[i].connected = i == 0;
        out[i].ready = i == 0 && stub_bt_ready;
        out[i].paired = true;
        out[i].battery = i == 0 ? 70 : -1;
    }
    return n;
}
int bt_found(struct bt_dev *out, int max)
{
    int n = max < stub_bt_found ? max : stub_bt_found;

    for (int i = 0; i < n; i++) {
        memset(&out[i], 0, sizeof(out[i]));
        snprintf(out[i].mac, sizeof(out[i].mac), "00:00:00:00:01:0%c", (char)('0' + i % 10));
        snprintf(out[i].name, sizeof(out[i].name), "New speaker %d", i);
    }
    return n;
}

enum bt_pair bt_pair_state(const char *mac, int *step)
{
    (void)mac;
    *step = 0;
    return BT_PAIR_NONE;
}

void bt_run(const char *cmd, const char *arg)
{
    (void)cmd;
    (void)arg;
}

bool bt_busy(void)
{
    return false;
}
bool bt_keep_awake(const char *dev)
{
    (void)dev;
    return false;
}
void bt_scan(const char *seconds)
{
    (void)seconds;
    stub_bt_scanning = true;
}
void bt_scan_stop(void)
{
    stub_bt_scanning = false;
}
bool bt_scanning(void)
{
    return stub_bt_scanning;
}
#else
int bt_paired(struct bt_dev *out, int max)
{
    if (max < 1)
        return 0;
    memset(&out[0], 0, sizeof(out[0]));
    snprintf(out[0].mac, sizeof(out[0].mac), "%s", "BT1");
    out[0].connected = true;
    out[0].ready = true;
    out[0].paired = true;
    out[0].battery = stub_bt_battery;
    return 1;
}
void bt_run(const char *cmd, const char *arg)
{
    if (!strcmp(cmd, "list"))
        stub_bt_lists++;
    if (!strcmp(cmd, "awake") || !strcmp(cmd, "sleep"))
        stub_bt_awake = !strcmp(cmd, "awake") && !strcmp(arg, "bt1");
}
bool bt_keep_awake(const char *dev)
{
    return stub_bt_awake && !strcmp(dev, "bt1");
}
void bt_ui_init(lv_obj_t *home)
{
    (void)home;
}

void bt_ui_open(void)
{
}

void bt_ui_close(void)
{
}

bool bt_ui_active(void)
{
    return stub_bt_working;
}

bool bt_ui_holding(void)
{
    return false;
}

bool bt_ui_working(void)
{
    return stub_bt_working;
}
#endif
