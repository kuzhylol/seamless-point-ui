#ifndef SP_MEMLOG_H
#define SP_MEMLOG_H
// One journal line with process and LVGL memory usage: at start, every 10 minutes,
// on demand and once when anonymous memory grows past a threshold.
// Call memlog_init() after lv_init() and ui_create().
void memlog_init(void);
// On-demand line, at most once a minute per reason
void memlog_note(const char *why);
#endif /* SP_MEMLOG_H */
