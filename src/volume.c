#include "volume.h"

#if SP_UI_ALSA

#include <alsa/asoundlib.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "ratelimit.h"

// Wait before reopening a mixer that failed, e.g. a speaker without an A2DP stream yet
#define VOLUME_RETRY_MS 3000
// Read errors repeat on every reopen while a speaker goes away
#define VOLUME_LOG_MS 60000

// USB: the DAC's own mixer. BT: BlueALSA, which forwards it to the speaker over AVRCP.
struct mixer {
    char id[sizeof(((struct airplay_dev *)0)->id)];
    snd_mixer_t *m;
    snd_mixer_elem_t *e;
    // BT goes through the control API: BlueALSA's single device names can repeat
    // (SCO for both HFP and HSP), and snd_mixer_load() then aborts in alsa-lib
    snd_ctl_t *ctl;
    snd_ctl_elem_id_t *vol;
    snd_ctl_elem_id_t *sw;
    unsigned channels;
    long min;
    long max;
};

static struct mixer mixers[AIRPLAY_DEV_MAX];

static struct {
    char id[sizeof(((struct airplay_dev *)0)->id)];
    unsigned long until;
} failed[AIRPLAY_DEV_MAX];

static unsigned long now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long)ts.tv_sec * 1000UL + (unsigned long)ts.tv_nsec / 1000000UL;
}

static bool in_backoff(const char *id)
{
    for (int i = 0; i < AIRPLAY_DEV_MAX; i++)
        if (failed[i].id[0] && !strcmp(failed[i].id, id))
            return now_ms() < failed[i].until;
    return false;
}

static void backoff(const char *id)
{
    int slot = 0;

    // Reuse the device's slot, else a free one, else the oldest
    for (int i = 0; i < AIRPLAY_DEV_MAX; i++) {
        if (!strcmp(failed[i].id, id) || !failed[i].id[0]) {
            slot = i;
            break;
        }
        if (failed[i].until < failed[slot].until)
            slot = i;
    }
    snprintf(failed[slot].id, sizeof(failed[slot].id), "%s", id);
    failed[slot].until = now_ms() + VOLUME_RETRY_MS;
}

// alsa-lib prints every failed open to stderr, retries are expected here
static void quiet_error(const char *file, int line, const char *func, int err, const char *fmt, ...)
{
    (void)file;
    (void)line;
    (void)func;
    (void)err;
    (void)fmt;
}

static void mixer_close(struct mixer *x)
{
    if (x->m)
        snd_mixer_close(x->m);
    if (x->ctl)
        snd_ctl_close(x->ctl);
    if (x->vol)
        snd_ctl_elem_id_free(x->vol);
    if (x->sw)
        snd_ctl_elem_id_free(x->sw);
    memset(x, 0, sizeof(*x));
}

// Why a Bluetooth volume can't be opened, logged once per device and reason
static void ctl_why(const char *name, const char *why, int err)
{
    static char last[AIRPLAY_DEV_MAX][96];
    char msg[96];
    int slot = 0;

    snprintf(msg, sizeof(msg), "%s: %s (%d)", name, why, err);
    for (int i = 0; i < AIRPLAY_DEV_MAX; i++) {
        if (!strcmp(last[i], msg))
            return;
        if (!last[i][0] || !strncmp(last[i], name, strlen(name))) {
            slot = i;
            break;
        }
    }
    snprintf(last[slot], sizeof(last[slot]), "%s", msg);
    fprintf(stderr, "seamless-point-ui: no volume for %s\n", msg);
}

// Volume and switch of the A2DP stream. With hands-free there is an SCO volume as well, another
// range on another stream.
static int ctl_open(struct mixer *x, const char *name)
{
    snd_ctl_elem_list_t *list = NULL;
    snd_ctl_elem_info_t *info = NULL;
    int pick = -1, ret = -1, err;
    unsigned n;

    if ((err = snd_ctl_open(&x->ctl, name, SND_CTL_NONBLOCK)) < 0) {
        x->ctl = NULL;
        ctl_why(name, "open", err);
        return -1;
    }
    if (snd_ctl_elem_list_malloc(&list) < 0 || snd_ctl_elem_info_malloc(&info) < 0 ||
        (err = snd_ctl_elem_list(x->ctl, list)) < 0) {
        ctl_why(name, "list", err);
        goto out;
    }
    n = snd_ctl_elem_list_get_count(list);
    if (!n) {
        ctl_why(name, "no controls yet", 0);
        goto out;
    }
    if (snd_ctl_elem_list_alloc_space(list, n) < 0 || (err = snd_ctl_elem_list(x->ctl, list)) < 0) {
        ctl_why(name, "list space", err);
        goto out;
    }
    n = snd_ctl_elem_list_get_used(list);
    for (unsigned i = 0; i < n; i++) {
        const char *e = snd_ctl_elem_list_get_name(list, i);

        if (!strcmp(e, "A2DP Playback Volume"))
            pick = (int)i;
    }
    if (pick < 0) {
        char names[80] = "";

        for (unsigned i = 0; i < n; i++)
            snprintf(names + strlen(names), sizeof(names) - strlen(names), "%s'%s'", i ? "," : "",
                     snd_ctl_elem_list_get_name(list, i));
        ctl_why(name, names, (int)n);
        goto out;
    }
    if (snd_ctl_elem_id_malloc(&x->vol) < 0)
        goto out;
    snd_ctl_elem_list_get_id(list, (unsigned)pick, x->vol);
    snd_ctl_elem_info_set_id(info, x->vol);
    if ((err = snd_ctl_elem_info(x->ctl, info)) < 0) {
        ctl_why(name, "info", err);
        goto out;
    }
    if (snd_ctl_elem_info_get_type(info) != SND_CTL_ELEM_TYPE_INTEGER || snd_ctl_elem_info_is_inactive(info)) {
        ctl_why(name, snd_ctl_elem_info_is_inactive(info) ? "inactive" : "not an integer", 0);
        goto out;
    }
    x->min = snd_ctl_elem_info_get_min(info);
    x->max = snd_ctl_elem_info_get_max(info);
    x->channels = snd_ctl_elem_info_get_count(info);
    // The matching switch, "... Playback Volume" -> "... Playback Switch"
    for (unsigned i = 0; i < n; i++) {
        const char *e = snd_ctl_elem_list_get_name(list, i), *v = snd_ctl_elem_list_get_name(list, (unsigned)pick);
        size_t base = strlen(v) - strlen("Volume");

        if (!strncmp(e, v, base) && !strcmp(e + base, "Switch") && snd_ctl_elem_id_malloc(&x->sw) == 0) {
            snd_ctl_elem_list_get_id(list, i, x->sw);
            break;
        }
    }
    // Volume changes from the speaker arrive as events, read them before each get
    snd_ctl_subscribe_events(x->ctl, 1);
    ret = x->max > x->min && x->channels ? 0 : -1;
    if (ret < 0)
        ctl_why(name, "empty range", (int)x->max);
out:
    if (list)
        snd_ctl_elem_list_free_space(list);
    snd_ctl_elem_list_free(list);
    snd_ctl_elem_info_free(info);
    return ret;
}

static int ctl_get(struct mixer *x, long *v)
{
    snd_ctl_event_t *ev;
    static uint32_t events_logged, read_logged;
    snd_ctl_elem_value_t *val;
    bool stale = false;
    int r;
    if (snd_ctl_event_malloc(&ev) < 0)
        return -1;
    while ((r = snd_ctl_read(x->ctl, ev)) > 0)
        if (snd_ctl_event_get_type(ev) == SND_CTL_EVENT_ELEM &&
            (snd_ctl_event_elem_get_mask(ev) == SND_CTL_EVENT_MASK_REMOVE ||
             (snd_ctl_event_elem_get_mask(ev) & SND_CTL_EVENT_MASK_ADD)))
            stale = true;
    snd_ctl_event_free(ev);
    if (stale)
        return -1;
    if (r < 0 && r != -EAGAIN) {
        if (log_due(&events_logged, (uint32_t)now_ms(), VOLUME_LOG_MS))
            fprintf(stderr, "seamless-point-ui: volume events failed (%d)\n", r);
        return -1;
    }
    if (snd_ctl_elem_value_malloc(&val) < 0)
        return -1;
    snd_ctl_elem_value_set_id(val, x->vol);
    r = snd_ctl_elem_read(x->ctl, val);
    *v = snd_ctl_elem_value_get_integer(val, 0);
    snd_ctl_elem_value_free(val);
    if (r < 0 && log_due(&read_logged, (uint32_t)now_ms(), VOLUME_LOG_MS))
        fprintf(stderr, "seamless-point-ui: volume read failed (%d)\n", r);
    return r < 0 ? -1 : 0;
}

static int ctl_set(struct mixer *x, long v, bool on)
{
    snd_ctl_elem_value_t *val;
    int r;

    if (snd_ctl_elem_value_malloc(&val) < 0)
        return -1;
    snd_ctl_elem_value_set_id(val, x->vol);
    for (unsigned c = 0; c < x->channels; c++)
        snd_ctl_elem_value_set_integer(val, c, v);
    r = snd_ctl_elem_write(x->ctl, val);
    if (r >= 0 && on && x->sw) {
        snd_ctl_elem_value_clear(val);
        snd_ctl_elem_value_set_id(val, x->sw);
        for (unsigned c = 0; c < x->channels; c++)
            snd_ctl_elem_value_set_boolean(val, c, 1);
        snd_ctl_elem_write(x->ctl, val);
    }
    snd_ctl_elem_value_free(val);
    return r < 0 ? -1 : 0;
}

static int ctl_name(const struct airplay_dev *d, char *out, size_t n)
{
    if (!d->bt) {
        if (!d->card[0])
            return -1;
        snprintf(out, n, "hw:%s", d->card);
        return 0;
    }
    // The device id is the MAC without colons
    if (strlen(d->id) != 12 || n < 32)
        return -1;
    strcpy(out, "bluealsa:DEV=");
    for (int i = 0; i < 6; i++)
        snprintf(out + strlen(out), n - strlen(out), i ? ":%.2s" : "%.2s", d->id + 2 * i);
    return 0;
}

static struct mixer *mixer_get(const struct airplay_dev *d)
{
    struct mixer *x = NULL;
    snd_mixer_elem_t *e;
    char name[48];

    // A slot is in use with either handle: Bluetooth has no snd_mixer, only the ctl.
    // Checking m alone reopened (and leaked) a BlueALSA ctl, with its D-Bus connection,
    // on every call until the bus refused root any more connections.
    for (int i = 0; i < AIRPLAY_DEV_MAX; i++)
        if ((mixers[i].m || mixers[i].ctl) && !strcmp(mixers[i].id, d->id))
            return &mixers[i];
    for (int i = 0; i < AIRPLAY_DEV_MAX && !x; i++)
        if (!mixers[i].m && !mixers[i].ctl)
            x = &mixers[i];
    if (!x || ctl_name(d, name, sizeof(name)) < 0 || in_backoff(d->id))
        return NULL;
    snd_lib_error_set_handler(quiet_error);

    if (d->bt) {
        if (ctl_open(x, name) < 0)
            goto fail;
        snprintf(x->id, sizeof(x->id), "%s", d->id);
        return x;
    }
    if (snd_mixer_open(&x->m, 0) < 0) {
        x->m = NULL;
        return NULL;
    }
    if (snd_mixer_attach(x->m, name) < 0 || snd_mixer_selem_register(x->m, NULL, NULL) < 0 ||
        snd_mixer_load(x->m) < 0)
        goto fail;
    // First active playback volume control
    for (e = snd_mixer_first_elem(x->m); e; e = snd_mixer_elem_next(e))
        if (snd_mixer_selem_is_active(e) && snd_mixer_selem_has_playback_volume(e))
            break;
    if (!e || snd_mixer_selem_get_playback_volume_range(e, &x->min, &x->max) < 0 || x->max <= x->min)
        goto fail;

    x->e = e;
    snprintf(x->id, sizeof(x->id), "%s", d->id);
    return x;
fail:
    mixer_close(x);
    backoff(d->id);
    return NULL;
}

int volume_get(const struct airplay_dev *d)
{
    struct mixer *x = mixer_get(d);
    long v;

    if (!x)
        return -1;
    if (x->ctl) {
        if (ctl_get(x, &v) < 0) {
            mixer_close(x);
            backoff(d->id);
            return -1;
        }
        return (int)(((v - x->min) * 100 + (x->max - x->min) / 2) / (x->max - x->min));
    }
    // Pick up changes made by AirPlay clients or the speaker's own buttons
    if (snd_mixer_handle_events(x->m) < 0 ||
        snd_mixer_selem_get_playback_volume(x->e, SND_MIXER_SCHN_FRONT_LEFT, &v) < 0) {
        mixer_close(x);
        backoff(d->id);
        return -1;
    }
    return (int)(((v - x->min) * 100 + (x->max - x->min) / 2) / (x->max - x->min));
}

int volume_set(const struct airplay_dev *d, int pct)
{
    struct mixer *x = mixer_get(d);

    if (!x)
        return -1;
    if (pct < 0)
        pct = 0;
    if (pct > 100)
        pct = 100;
    if (x->ctl) {
        if (ctl_set(x, x->min + ((x->max - x->min) * pct + 50) / 100, pct > 0) < 0) {
            mixer_close(x);
            backoff(d->id);
            return -1;
        }
        return 0;
    }
    if (snd_mixer_selem_set_playback_volume_all(x->e, x->min + ((x->max - x->min) * pct + 50) / 100) < 0) {
        mixer_close(x);
        backoff(d->id);
        return -1;
    }
    if (pct > 0 && snd_mixer_selem_has_playback_switch(x->e))
        snd_mixer_selem_set_playback_switch_all(x->e, 1);
    return 0;
}

void volume_close_all(void)
{
    for (int i = 0; i < AIRPLAY_DEV_MAX; i++)
        mixer_close(&mixers[i]);
}

#else

// Built without alsa-lib (host simulator): no hardware volume
int volume_get(const struct airplay_dev *d)
{
    (void)d;
    return -1;
}

int volume_set(const struct airplay_dev *d, int pct)
{
    (void)d;
    (void)pct;
    return -1;
}

void volume_close_all(void)
{
}

#endif
