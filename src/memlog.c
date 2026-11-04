#include "memlog.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "lvgl.h"

// mallinfo2() exists since glibc 2.33, with LVGL's builtin pool its own monitor is used
#if LV_USE_STDLIB_MALLOC != LV_STDLIB_BUILTIN && defined(__GLIBC__) && \
    (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 33))
#include <malloc.h>
#define MEMLOG_MALLINFO2 1
#endif

#define MEMLOG_PERIOD_MS (10 * 60 * 1000)
#define MEMLOG_NOTE_MS (60 * 1000)
// Anonymous memory this far above the start value gets one "growth" line
#define MEMLOG_GROWTH_KB (16 * 1024)

static long start_anon = -1;
static bool grown;
static struct {
    const char *why;
    uint32_t at;
} notes[4];

// Resident and anonymous resident (minus file-backed pages like the mapped fonts)
static bool rss_kb(long *rss, long *anon)
{
    long res, shared, page = sysconf(_SC_PAGESIZE) / 1024;
    FILE *f = fopen("/proc/self/statm", "r");
    int n;

    *rss = *anon = -1;
    if (!f)
        return false;
    n = fscanf(f, "%*s %ld %ld", &res, &shared);
    fclose(f);
    if (n != 2)
        return false;
    *rss = res * page;
    *anon = (res - shared) * page;
    return true;
}

static lv_obj_tree_walk_res_t count_cb(lv_obj_t *obj, void *user)
{
    (void)obj;
    (*(unsigned *)user)++;
    return LV_OBJ_TREE_WALK_NEXT;
}

static unsigned objs_count(void)
{
    unsigned n = 0;

    lv_obj_tree_walk(NULL, count_cb, &n);
    if (!lv_display_get_default())
        return n;
    lv_obj_tree_walk(lv_layer_top(), count_cb, &n);
    lv_obj_tree_walk(lv_layer_sys(), count_cb, &n);
    lv_obj_tree_walk(lv_layer_bottom(), count_cb, &n);
    return n;
}

static unsigned timers_count(void)
{
    unsigned n = 0;

    for (lv_timer_t *t = lv_timer_get_next(NULL); t; t = lv_timer_get_next(t))
        n++;
    return n;
}

static void heap_fmt(char *buf, size_t n)
{
#if LV_USE_STDLIB_MALLOC == LV_STDLIB_BUILTIN
    lv_mem_monitor_t m;

    lv_mem_monitor(&m);
    snprintf(buf, n, ", lv %u/%u kB, frag %u%%, free block %u B",
             (unsigned)((m.total_size - m.free_size) / 1024), (unsigned)(m.total_size / 1024),
             (unsigned)m.frag_pct, (unsigned)m.free_biggest_size);
#elif defined(MEMLOG_MALLINFO2)
    struct mallinfo2 mi = mallinfo2();

    snprintf(buf, n, ", heap %zu kB", (mi.uordblks + mi.hblkhd) / 1024);
#else
    if (n)
        buf[0] = '\0';
#endif
}

static void memlog_print(const char *why)
{
    char heap[80];
    long rss, anon;
    bool ok = rss_kb(&rss, &anon);

    heap_fmt(heap, sizeof(heap));
    fprintf(stderr, "seamless-point-ui: mem %s: rss %ld kB, anon %ld kB (%+ld)%s, objs %u, timers %u\n",
            why, rss, anon, ok && start_anon >= 0 ? anon - start_anon : 0, heap, objs_count(),
            timers_count());
    if (!grown && ok && start_anon >= 0 && anon - start_anon > MEMLOG_GROWTH_KB) {
        grown = true;
        memlog_print("growth");
    }
}

static void periodic_cb(lv_timer_t *t)
{
    (void)t;
    memlog_print("periodic");
}

#if LV_USE_LOG
// Keeps LVGL's own output and adds a memory line when it reports running out
static void log_cb(lv_log_level_t level, const char *buf)
{
#if LV_LOG_PRINTF
    fputs(buf, stdout);
    fflush(stdout);
#endif
    if (level >= LV_LOG_LEVEL_WARN && strstr(buf, "memory"))
        memlog_note("lvgl");
}
#endif

void memlog_note(const char *why)
{
    size_t i;

    for (i = 0; i < sizeof(notes) / sizeof(notes[0]) && notes[i].why; i++) {
        if (strcmp(notes[i].why, why))
            continue;
        if (lv_tick_elaps(notes[i].at) < MEMLOG_NOTE_MS)
            return;
        notes[i].at = lv_tick_get();
        memlog_print(why);
        return;
    }
    if (i < sizeof(notes) / sizeof(notes[0])) {
        notes[i].why = why;
        notes[i].at = lv_tick_get();
    }
    memlog_print(why);
}

void memlog_init(void)
{
    long rss;

#if LV_USE_LOG
    lv_log_register_print_cb(log_cb);
#endif
    rss_kb(&rss, &start_anon);
    memlog_print("start");
    lv_timer_create(periodic_cb, MEMLOG_PERIOD_MS, NULL);
}
